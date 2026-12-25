#include "audio_route.hpp"
#include "main_loop_wait.hpp"

#include <json-glib/json-glib.h>
#include <chrono>
#include <filesystem>
#include <algorithm>

namespace Contrail {
namespace {

bool PhonePort(const std::string &port, const char *what) {
  auto *lower = g_ascii_strdown(port.c_str(), -1);
  const auto result = std::string(lower).find(what) != std::string::npos;
  g_free(lower);
  return result;
}

bool WiredPort(const std::string &port) {
  return PhonePort(port, "wired") || PhonePort(port, "headset") || PhonePort(port, "headphone");
}

// pactl's JSON has this in place of any text that isn't ASCII, whatever the locale: a sink's description is
// translated, so this is what it is on a phone in Russian.
constexpr auto kLostText = "(null)";

// "HiFi (Earpiece, Mic)" is the UCM verb "HiFi" with these devices. Another verb is another use of the card
// ("Voice Call" connects the modem), so a call never changes it.
std::string ProfileVerb(const std::string &profile) {
  return profile.substr(0, profile.find(" ("));
}

// A port as a key of the volumes file: UCM's "[Out] Earpiece" has characters a key can't have.
std::string VolumeKey(const std::string &port) {
  auto result = std::string();
  for (const auto c : port) {
    if (g_ascii_isalnum(c) || c == '-' || c == '_' || c == '.') result += c;
    else if (!result.empty() && result.back() != '-') result += '-';
  }
  return result;
}

// PulseAudio's 100%. The earpiece is quiet: a call starts loud enough on it.
constexpr auto kNormalVolume = 65536;
constexpr auto kEarpieceVolume = kNormalVolume * 4 / 5;
constexpr auto kVolumesGroup = "call-volume";
// How long the destructor waits for pactl to put the port and volume back.
constexpr auto kFinishTimeout = std::chrono::milliseconds(5000);

std::string String(JsonObject *object, const char *key) {
  auto *node = object ? json_object_get_member(object, key) : nullptr;
  return node && JSON_NODE_HOLDS_VALUE(node) && json_node_get_value_type(node) == G_TYPE_STRING
      ? json_node_get_string(node) : "";
}
JsonObject *Object(JsonObject *object, const char *key) {
  return object && json_object_has_member(object, key) ? json_object_get_object_member(object, key) : nullptr;
}
JsonArray *Array(JsonObject *object, const char *key) {
  return object && json_object_has_member(object, key) ? json_object_get_array_member(object, key) : nullptr;
}

} // namespace

AudioRoute::AudioRoute(Changed changed, std::string volumesFile)
    : _cancel(g_cancellable_new()), _changed(std::move(changed)), _volumesFile(std::move(volumesFile)) {
  auto *settings = g_key_file_new();
  if (!_volumesFile.empty() && g_key_file_load_from_file(settings, _volumesFile.c_str(), G_KEY_FILE_NONE, nullptr)) {
    auto **keys = g_key_file_get_keys(settings, kVolumesGroup, nullptr, nullptr);
    for (auto **key = keys; key && *key; ++key) {
      const auto volume = g_key_file_get_integer(settings, kVolumesGroup, *key, nullptr);
      if (volume >= 0) _callVolumes[*key] = volume;
    }
    g_strfreev(keys);
  }
  g_key_file_unref(settings);
}

AudioRoute::~AudioRoute() {
  _changed = nullptr;
  end();
  // Finish restoring the media port and volume while callbacks can still reach this object. A pactl that
  // hangs is killed below after the deadline.
  if (!WaitOnMainLoop([this] { return !busy(); }, kFinishTimeout)) g_warning("audio route: pactl did not finish");
  _alive.reset();
  g_cancellable_cancel(_cancel);
  if (_process) { g_subprocess_force_exit(_process); g_clear_object(&_process); }
  stopMonitor();
  g_object_unref(_cancel);
}

void AudioRoute::notify() { if (_changed) _changed(); }

void AudioRoute::run(std::vector<std::string> arguments, std::function<void(int, const std::string &)> done) {
  _queue.push_back({std::move(arguments), std::move(done)});
  next();
}

void AudioRoute::next() {
  if (_process || _queue.empty()) return;
  _running = std::move(_queue.front());
  _queue.pop_front();
  auto args = std::vector<const char *>{"pactl"};
  for (const auto &arg : _running.arguments) args.push_back(arg.c_str());
  args.push_back(nullptr);
  auto *launcher = g_subprocess_launcher_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
  g_subprocess_launcher_setenv(launcher, "LC_ALL", "C", TRUE);
  _process = g_subprocess_launcher_spawnv(launcher, args.data(), nullptr);
  g_object_unref(launcher);
  if (!_process) {
    auto command = std::move(_running);
    _running = {};
    if (command.done) command.done(-1, {});
    next();
    return;
  }
  using Pending = std::pair<AudioRoute *, std::weak_ptr<char>>;
  g_subprocess_communicate_utf8_async(_process, nullptr, _cancel,
      +[](GObject *source, GAsyncResult *result, gpointer data) {
        auto pending = std::unique_ptr<Pending>(static_cast<Pending *>(data));
        gchar *output = nullptr;
        const auto ok = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &output, nullptr, nullptr);
        if (!pending->second.expired()) {
          auto *self = pending->first;
          const auto code = ok && g_subprocess_get_if_exited(G_SUBPROCESS(source))
              ? g_subprocess_get_exit_status(G_SUBPROCESS(source)) : -1;
          auto command = std::move(self->_running);
          self->_running = {};
          g_clear_object(&self->_process);
          if (command.done) command.done(code, output ? output : "");
          self->next();
          if (!self->busy()) WakeMainLoopWaits();
        }
        g_free(output);
      }, new Pending(this, _alive));
}

void AudioRoute::begin(bool video) {
  // A restore left over from the previous call keeps its original port: this call continues from it.
  _active = true;
  _video = video;
  _currentId.clear();
  _knownDefaultGroup.clear();
  _outputs.clear();
  startMonitor();
  query();
  notify();
}

void AudioRoute::startMonitor() {
  if (_monitor) return;
  auto *launcher = g_subprocess_launcher_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
  g_subprocess_launcher_setenv(launcher, "LC_ALL", "C", TRUE);
  const char *arguments[] = {"pactl", "subscribe", nullptr};
  _monitor = g_subprocess_launcher_spawnv(launcher, arguments, nullptr);
  g_object_unref(launcher);
  if (!_monitor) return;
  _events = g_data_input_stream_new(g_subprocess_get_stdout_pipe(_monitor));
  readEvent();
}

void AudioRoute::readEvent() {
  if (!_events) return;
  using Pending = std::pair<AudioRoute *, std::weak_ptr<char>>;
  g_data_input_stream_read_line_async(_events, G_PRIORITY_DEFAULT, _cancel,
      +[](GObject *source, GAsyncResult *result, gpointer data) {
        auto pending = std::unique_ptr<Pending>(static_cast<Pending *>(data));
        auto *line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source), result, nullptr, nullptr);
        if (!pending->second.expired()) {
          auto *self = pending->first;
          if (line && self->_events == G_DATA_INPUT_STREAM(source)) {
            const auto text = std::string(line);
            if (self->_active && (text.find("sink #") != std::string::npos
                || text.find("server") != std::string::npos || text.find("card #") != std::string::npos)) self->query();
            self->readEvent();
          }
        }
        g_free(line);
      }, new Pending(this, _alive));
}

void AudioRoute::stopMonitor() {
  if (_monitor) g_subprocess_force_exit(_monitor);
  g_clear_object(&_events);
  g_clear_object(&_monitor);
}

void AudioRoute::query() {
  if (_queryQueued) return;
  _queryQueued = true;
  run({"--format=json", "info"}, [this](int code, const std::string &output) {
    auto *parser = json_parser_new();
    _defaultSink.clear();
    if (code == 0 && json_parser_load_from_data(parser, output.data(), output.size(), nullptr)) {
      auto *root = json_parser_get_root(parser);
      if (JSON_NODE_HOLDS_OBJECT(root)) _defaultSink = String(json_node_get_object(root), "default_sink_name");
    }
    g_object_unref(parser);
  });
  run({"--format=json", "list", "cards"}, [this](int code, const std::string &output) {
    _cards.clear();
    if (code == 0) parseCards(output);
  });
  run({"--format=json", "list", "sinks"}, [this](int code, const std::string &output) {
    _queryQueued = false;
    _sinks.clear();
    if (code == 0) parseSinks(output);
    const auto lost = std::any_of(_sinks.begin(), _sinks.end(), [&](const Sink &sink) {
      return !sink.skip && sink.description == kLostText && !_descriptions.contains(sink.name);
    });
    if (!lost) { queried(); return; }
    // First in the queue: the lists above are still current when it is done.
    _queue.push_front({{"list", "sinks"}, [this](int code, const std::string &output) {
      if (code == 0) parseDescriptions(output);
      queried();
    }});
  });
}

// The plain listing has the text as it is.
void AudioRoute::parseDescriptions(const std::string &text) {
  auto **lines = g_strsplit(text.c_str(), "\n", -1);
  auto name = std::string();
  for (auto **line = lines; *line; ++line) {
    if (g_str_has_prefix(*line, "\tName: ")) name = *line + 7;
    else if (g_str_has_prefix(*line, "\tDescription: ") && !name.empty()) _descriptions[name] = *line + 14;
  }
  g_strfreev(lines);
}

void AudioRoute::parseCards(const std::string &json) {
  auto *parser = json_parser_new();
  if (!json_parser_load_from_data(parser, json.data(), json.size(), nullptr)
      || !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(parser))) { g_object_unref(parser); return; }
  auto *array = json_node_get_array(json_parser_get_root(parser));
  // Profiles and ports are objects keyed by name; without any, pactl may give another type.
  const auto members = [](JsonObject *object, const char *key, const std::function<void(const char *, JsonObject *)> &each) {
    auto *node = json_object_get_member(object, key);
    if (!node || !JSON_NODE_HOLDS_OBJECT(node)) return;
    auto *names = json_object_get_members(json_node_get_object(node));
    for (auto *p = names; p; p = p->next) {
      auto *member = json_object_get_member(json_node_get_object(node), static_cast<const char *>(p->data));
      if (JSON_NODE_HOLDS_OBJECT(member)) each(static_cast<const char *>(p->data), json_node_get_object(member));
    }
    g_list_free(names);
  };
  for (guint i = 0; i < json_array_get_length(array); ++i) {
    auto *object = json_array_get_object_element(array, i);
    auto card = Card{.name = String(object, "name"), .activeProfile = String(object, "active_profile")};
    members(object, "profiles", [&](const char *name, JsonObject *profile) {
      if (json_object_get_boolean_member_with_default(profile, "available", TRUE)
          && json_object_get_int_member_with_default(profile, "sinks", 0) > 0) {
        card.profiles.push_back({name, int(json_object_get_int_member_with_default(profile, "priority", 0))});
      }
    });
    members(object, "ports", [&](const char *name, JsonObject *port) {
      if (String(port, "availability") == "not available") return;
      auto result = CardPort{.name = name};
      if (auto *profiles = Array(port, "profiles")) for (guint j = 0; j < json_array_get_length(profiles); ++j) {
        if (const auto *profile = json_array_get_string_element(profiles, j)) result.profiles.push_back(profile);
      }
      card.ports.push_back(std::move(result));
    });
    _cards.push_back(std::move(card));
  }
  g_object_unref(parser);
}

void AudioRoute::parseSinks(const std::string &json) {
  auto *parser = json_parser_new();
  if (!json_parser_load_from_data(parser, json.data(), json.size(), nullptr)
      || !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(parser))) { g_object_unref(parser); return; }
  auto *array = json_node_get_array(json_parser_get_root(parser));
  auto devices = std::vector<std::string>();
  for (guint i = 0; i < json_array_get_length(array); ++i) {
    auto *object = json_array_get_object_element(array, i);
    auto *properties = Object(object, "properties");
    auto sink = Sink{.name = String(object, "name"), .description = String(object, "description"),
        .activePort = String(object, "active_port"), .bus = String(properties, "device.bus"),
        .formFactor = String(properties, "device.form_factor"), .card = String(properties, "device.name")};
    if (sink.description.empty()) sink.description = sink.name;
    if (auto *volume = Object(object, "volume")) {
      auto *members = json_object_get_members(volume);
      for (auto *p = members; p; p = p->next) {
        auto *channel = Object(volume, static_cast<const char *>(p->data));
        if (channel && json_object_has_member(channel, "value")) {
          sink.volume = std::max(sink.volume, int(json_object_get_int_member(channel, "value")));
        }
      }
      g_list_free(members);
    }
    auto anyAvailable = false;
    if (auto *ports = Array(object, "ports")) for (guint j = 0; j < json_array_get_length(ports); ++j) {
      auto *port = json_array_get_object_element(ports, j);
      const auto available = String(port, "availability") != "not available";
      sink.ports.push_back({String(port, "name"), available});
      anyAvailable = anyAvailable || available;
    }
    sink.skip = String(object, "driver").find("null-sink") != std::string::npos
        || sink.name.starts_with("auto_null") || sink.name.starts_with("sink.fake")
        || (!sink.ports.empty() && !anyAvailable);
    _sinks.push_back(std::move(sink));
  }
  g_object_unref(parser);
}

AudioRoute::Sink *AudioRoute::sink(const std::string &name) {
  const auto i = std::find_if(_sinks.begin(), _sinks.end(), [&](const Sink &sink) { return sink.name == name; });
  return i == _sinks.end() ? nullptr : &*i;
}

AudioRoute::Card *AudioRoute::card(const std::string &name) {
  const auto i = std::find_if(_cards.begin(), _cards.end(), [&](const Card &card) { return card.name == name; });
  return i == _cards.end() ? nullptr : &*i;
}

const AudioRoute::Output *AudioRoute::find(const std::string &id) const {
  const auto i = std::find_if(_outputs.begin(), _outputs.end(), [&](const Output &output) { return output.id == id; });
  return i == _outputs.end() ? nullptr : &*i;
}

const AudioRoute::Output *AudioRoute::current() const {
  return find(_currentId);
}

namespace {
// The outputs one device chooses between: the ports of a sink or of a card.
const std::string &Group(const AudioRoute::Output &output) { return output.card.empty() ? output.sink : output.card; }
} // namespace

// Empty when the default sink is none of the outputs, as while a card changes its profile.
std::string AudioRoute::defaultGroup() const {
  if (_defaultSink.empty()) return {};
  for (const auto &output : _outputs) if (output.sink == _defaultSink) return Group(output);
  return {};
}

const AudioRoute::Output *AudioRoute::preferred() const {
  if (_outputs.empty()) return nullptr;
  const auto byDefault = defaultGroup();
  const auto group = byDefault.empty() ? Group(_outputs.front()) : byDefault;
  const Output *earpiece = nullptr, *speaker = nullptr, *wired = nullptr, *whole = nullptr;
  for (const auto &output : _outputs) {
    if (Group(output) != group) continue;
    if (output.port.empty()) whole = &output;
    else if (output.kind == Kind::Earpiece) earpiece = &output;
    else if (output.kind == Kind::Speaker) speaker = &output;
    else if (output.kind == Kind::Headphones) wired = &output;
  }
  if (whole) return whole;
  if (wired) return wired;
  const auto builtIn = _video ? speaker : earpiece;
  return builtIn ? builtIn : &_outputs.front();
}

// A card that has the earpiece and the loudspeaker in different profiles of the verb it is in now.
void AudioRoute::addCardOutputs(const Card &card) {
  const auto verb = ProfileVerb(card.activeProfile);
  const auto profileFor = [&](const CardPort &port) {
    const Profile *best = nullptr;
    for (const auto &profile : card.profiles) {
      if (ProfileVerb(profile.name) != verb
          || std::find(port.profiles.begin(), port.profiles.end(), profile.name) == port.profiles.end()) continue;
      // The active one stays when it has the port: it was chosen for the microphone too.
      if (profile.name == card.activeProfile) return profile.name;
      if (!best || profile.priority > best->priority) best = &profile;
    }
    return best ? best->name : std::string();
  };
  std::vector<Output> outputs;
  const auto has = [&](Kind kind) {
    return std::any_of(outputs.begin(), outputs.end(), [&](const Output &output) { return output.kind == kind; });
  };
  for (const auto &port : card.ports) {
    // UCM's names; inputs ("[In] Headset") aren't outputs.
    const auto kind = PhonePort(port.name, "[in]") ? Kind::Other
        : PhonePort(port.name, "earpiece") ? Kind::Earpiece
        : PhonePort(port.name, "speaker") ? Kind::Speaker
        : WiredPort(port.name) ? Kind::Headphones
        : Kind::Other;
    const auto profile = kind == Kind::Other || has(kind) ? std::string() : profileFor(port);
    if (profile.empty()) continue;
    auto output = Output{.id = card.name + '/' + port.name, .port = port.name, .kind = kind, .card = card.name,
        .profile = profile};
    for (const auto &sink : _sinks) if (!sink.skip && sink.card == card.name && sink.activePort == port.name) {
      output.sink = sink.name;
      output.device = sink.device;
    }
    outputs.push_back(std::move(output));
  }
  if (!has(Kind::Earpiece) || !has(Kind::Speaker)) return;
  std::sort(outputs.begin(), outputs.end(), [](const Output &a, const Output &b) { return a.kind < b.kind; });
  _outputs.insert(_outputs.end(), outputs.begin(), outputs.end());
}

void AudioRoute::queried() {
  std::vector<std::string> previous;
  for (const auto &output : _outputs) previous.push_back(output.id);
  _outputs.clear();
  auto devices = std::vector<std::string>();
  for (auto &sink : _sinks) {
    if (sink.description == kLostText) {
      const auto found = _descriptions.find(sink.name);
      sink.description = found != _descriptions.end() ? found->second : sink.name;
    }
    sink.device = sink.description;
    for (auto count = 1; std::find(devices.begin(), devices.end(), sink.device) != devices.end();) {
      sink.device = sink.description + " #" + std::to_string(++count);
    }
    devices.push_back(sink.device);
  }
  const auto bothPorts = [](const Sink &sink) {
    const auto has = [&](const char *what) {
      return std::any_of(sink.ports.begin(), sink.ports.end(), [&](const Port &port) {
        return port.available && PhonePort(port.name, what);
      });
    };
    return !sink.skip && has("earpiece") && has("speaker");
  };
  for (const auto &card : _cards) {
    if (std::none_of(_sinks.begin(), _sinks.end(), [&](const Sink &sink) {
          return sink.card == card.name && bothPorts(sink);
        })) addCardOutputs(card);
  }
  for (const auto &sink : _sinks) {
    if (sink.skip || std::any_of(_outputs.begin(), _outputs.end(), [&](const Output &output) {
          return !output.card.empty() && output.sink == sink.name;
        })) continue;
    std::string earpiece, speaker, wired;
    for (const auto &port : sink.ports) {
      if (!port.available) continue;
      if (PhonePort(port.name, "earpiece")) earpiece = port.name;
      else if (PhonePort(port.name, "speaker")) speaker = port.name;
      else if (WiredPort(port.name) && wired.empty()) wired = port.name;
    }
    if (!earpiece.empty() && !speaker.empty()) {
      const auto add = [&](const std::string &port, Kind kind) {
        _outputs.push_back({sink.name + '/' + port, sink.name, port, std::string(), sink.device, kind});
      };
      add(earpiece, Kind::Earpiece);
      add(speaker, Kind::Speaker);
      if (!wired.empty()) add(wired, Kind::Headphones);
      continue;
    }
    const auto kind = (sink.bus == "bluetooth" || sink.name.starts_with("bluez"))
        ? Kind::Bluetooth
        : (sink.formFactor == "headphone" || sink.formFactor == "headset"
            || WiredPort(sink.activePort))
        ? Kind::Headphones
        : Kind::Other;
    _outputs.push_back({sink.name, sink.name, std::string(), sink.description, sink.device, kind});
  }

  if (!_active) {
    // After the call. A call starting meanwhile queries after these commands and starts from the result.
    if (_restoreCard.empty()) restore();
    else restoreProfile();
    _restoreSink.clear();
    _originalPort.clear();
    _selectedPort.clear();
    _restoreCard.clear();
    _originalProfile.clear();
    _selectedProfile.clear();
    _originalVolume = _appliedVolume = -1;
    notify();
    return;
  }
  settleProfile();
  trackVolume();

  // During the call: follow the system to a newly connected device, as the phone apps do. The default sink
  // that a changed profile brings is the same device.
  const auto group = defaultGroup();
  const auto defaultChanged = !_knownDefaultGroup.empty() && !group.empty() && group != _knownDefaultGroup;
  if (!group.empty()) _knownDefaultGroup = group;
  const Output *target = find(_currentId);
  if (!target || defaultChanged) {
    target = preferred();
  } else if (!previous.empty()) {
    for (const auto &output : _outputs) {
      if (std::find(previous.begin(), previous.end(), output.id) == previous.end() && (output.kind == Kind::Headphones || output.kind == Kind::Bluetooth)) {
        target = &output;
      }
    }
  }
  if (target && target->id != _currentId) apply(*target);
  else notify();
}

// Puts the phone's port and volume back, unless the port was changed by someone else since.
void AudioRoute::restore() {
  const auto target = _restoreSink.empty() ? nullptr : sink(_restoreSink);
  if (target) {
    const auto name = target->name;
    const auto ours = target->activePort == _selectedPort;
    if (ours) trackVolume();
    if (ours && _selectedPort != _originalPort) {
      const auto original = _originalPort;
      run({"set-sink-port", name, original}, [=, this](int code, const std::string &) {
        if (code == 0) if (const auto target = sink(name)) target->activePort = original;
      });
    }
    // The volume goes back also after another app moved the port, unless that changed the volume too.
    if (_originalVolume >= 0 && (ours || target->volume == _appliedVolume)
        && (target->volume != _originalVolume || _volumesPending)) {
      setVolume(name, _originalVolume, false);
    }
  }
}

// The same for a card: the volume belongs to the port's own sink, so it goes back before the profile.
void AudioRoute::restoreProfile() {
  const auto target = card(_restoreCard);
  if (!target) return;
  if (const auto held = _restoreSink.empty() ? nullptr : sink(_restoreSink); held && _originalVolume >= 0) {
    trackVolume();
    if (held->volume != _originalVolume || _volumesPending) setVolume(held->name, _originalVolume, false);
  }
  if (target->activeProfile == _selectedProfile && _selectedProfile != _originalProfile) {
    run({"set-card-profile", target->name, _originalProfile}, nullptr);
  }
}

void AudioRoute::select(const std::string &id) {
  if (!_active) return;
  if (const auto output = find(id)) apply(*output);
}

void AudioRoute::apply(const Output &output) {
  if (!output.card.empty()) { applyProfile(output); return; }
  _currentId = output.id;
  const auto target = output.port.empty() ? nullptr : sink(output.sink);
  if (target) {
    if (_restoreSink.empty()) {
      _restoreSink = target->name;
      _originalPort = _selectedPort = target->activePort;
      _originalVolume = target->volume;
    }
    const auto name = output.sink;
    const auto port = output.port;
    if (target->activePort != port) {
      run({"set-sink-port", name, port}, [=, this](int code, const std::string &) {
        const auto target = sink(name);
        if (code == 0) {
          if (target) target->activePort = port;
          _selectedPort = port;
        } else if (target && _currentId == name + '/' + port) {
          // The route stays where the sound actually is.
          const auto actual = find(name + '/' + target->activePort);
          _currentId = actual ? actual->id : std::string();
        }
        notify();
      });
    }
    // Queued right after the port: no query sees the new port with the old volume.
    const auto saved = _callVolumes.find(VolumeKey(port));
    const auto volume = saved != _callVolumes.end() ? saved->second
        : output.kind == Kind::Earpiece ? kEarpieceVolume
        : _originalVolume;
    if (volume >= 0 && (volume != target->volume || _volumesPending)) setVolume(name, volume);
    else _appliedVolume = target->volume;
  }
  notify();
}

void AudioRoute::applyProfile(const Output &output) {
  _currentId = output.id;
  const auto target = card(output.card);
  if (target && (target->activeProfile != output.profile || _profilesPending)) {
    if (_restoreCard.empty()) {
      _restoreCard = target->name;
      _originalProfile = _selectedProfile = target->activeProfile;
    }
    // The port the call leaves gets its volume back while it still has a sink.
    if (!_restoreSink.empty() && _originalVolume >= 0) setVolume(_restoreSink, _originalVolume, false);
    _restoreSink.clear();
    _originalVolume = _appliedVolume = -1;
    const auto name = output.card;
    const auto profile = output.profile;
    ++_profilesPending;
    run({"set-card-profile", name, profile}, [=, this](int code, const std::string &) {
      --_profilesPending;
      const auto target = card(name);
      if (code == 0) {
        _selectedProfile = profile;
        if (target) target->activeProfile = profile;
      } else if (!_profilesPending) {
        // The route stays where the sound actually is.
        for (const auto &output : _outputs) {
          if (target && output.card == name && output.profile == target->activeProfile) _currentId = output.id;
        }
      }
      // The port's sink is a new one: its volume is set when it is there (settleProfile).
      if (_active) query();
    });
  } else {
    if (target && _restoreCard.empty()) {
      _restoreCard = target->name;
      _originalProfile = _selectedProfile = target->activeProfile;
    }
    settleProfile();
  }
  notify();
}

// Gives the current port of a card the call's volume, once its sink has appeared.
void AudioRoute::settleProfile() {
  const auto output = find(_currentId);
  if (!output || output->card.empty() || output->sink.empty() || _profilesPending || !_restoreSink.empty()) return;
  const auto target = sink(output->sink);
  if (!target || target->volume < 0) return;
  _restoreSink = target->name;
  _originalVolume = target->volume;
  const auto saved = _callVolumes.find(VolumeKey(output->port));
  const auto volume = saved != _callVolumes.end() ? saved->second
      : output->kind == Kind::Earpiece ? kEarpieceVolume
      : target->volume;
  if (volume != target->volume) setVolume(target->name, volume);
  else _appliedVolume = volume;
}

void AudioRoute::setVolume(const std::string &name, int volume, bool call) {
  ++_volumesPending;
  run({"set-sink-volume", name, std::to_string(volume)}, [=, this](int code, const std::string &) {
    --_volumesPending;
    if (code != 0) return;
    if (const auto target = sink(name)) target->volume = volume;
    if (call) _appliedVolume = volume;
  });
}

// A volume changed during the call (the volume keys, the shell's slider) belongs to the call's port.
void AudioRoute::trackVolume() {
  const auto output = find(_currentId);
  const auto target = _restoreSink.empty() ? nullptr : sink(_restoreSink);
  if (_volumesPending || !output || !target || output->sink != target->name || output->port != target->activePort
      || target->volume < 0 || target->volume == _appliedVolume) {
    return;
  }
  if (_appliedVolume >= 0) rememberVolume(output->port, target->volume);
  _appliedVolume = target->volume;
}

void AudioRoute::rememberVolume(const std::string &port, int volume) {
  _callVolumes[VolumeKey(port)] = volume;
  if (_volumesFile.empty()) return;
  auto *settings = g_key_file_new();
  for (const auto &[name, saved] : _callVolumes) g_key_file_set_integer(settings, kVolumesGroup, name.c_str(), saved);
  const auto directory = std::filesystem::path(_volumesFile).parent_path().string();
  g_mkdir_with_parents(directory.c_str(), 0700);
  g_key_file_save_to_file(settings, _volumesFile.c_str(), nullptr);
  g_key_file_unref(settings);
}

void AudioRoute::end() {
  _active = false;
  stopMonitor();
  if (!_restoreSink.empty() || !_restoreCard.empty()) query();
}

} // namespace Contrail
