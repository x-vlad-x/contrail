#include "audio_route.hpp"
#include <glib.h>
#include <glib/gstdio.h>
#include <chrono>
#include <filesystem>
#include <memory>
#include <sys/stat.h>

using namespace Contrail;

namespace {
std::string Read(const std::string &path) {
  gchar *text = nullptr;
  if (!g_file_get_contents(path.c_str(), &text, nullptr, nullptr)) return {};
  auto result = std::string(text);
  g_free(text);
  return result;
}
void Wait(const std::function<bool()> &condition) {
  auto *loop = g_main_loop_new(nullptr, FALSE);
  auto state = std::pair(loop, &condition);
  const auto poll = g_timeout_add(10, +[](gpointer data) -> gboolean {
    auto &pending = *static_cast<std::pair<GMainLoop *, const std::function<bool()> *> *>(data);
    if ((*pending.second)()) g_main_loop_quit(pending.first);
    return G_SOURCE_CONTINUE;
  }, &state);
  const auto timeout = g_timeout_add_seconds(5, +[](gpointer) -> gboolean {
    g_error("Audio route did not settle"); return G_SOURCE_REMOVE;
  }, nullptr);
  g_main_loop_run(loop);
  g_source_remove(poll);
  g_source_remove(timeout);
  g_main_loop_unref(loop);
}

// A phone with ALSA UCM, as pactl lists a Pixel 9 Pro XL on PipeWire: the earpiece and the loudspeaker are in
// different profiles of the card, and the active profile makes the only sink.
void CardProfiles(const std::string &directory) {
  const auto script = directory + "/pactl";
  const char code[] = R"python(#!/usr/bin/python3
import json, os, sys
root = os.environ['CONTRAIL_ROUTE_TEST_DIR']
path = root + '/card.json'
args = sys.argv[1:]
if args == ['subscribe']:
    fd = os.open(root + '/events', os.O_RDWR)
    for line in os.fdopen(fd):
        print("Event 'change' on card #49", flush=True)
    sys.exit(0)
state = json.load(open(path))
port = 'Earpiece' if 'Earpiece' in state['profile'] else 'Speaker'
name = 'alsa_output.phone.%s__%s__sink' % (state['profile'].split(' (')[0].replace(' ', '_'), port)
def profile(priority): return {'sinks': 1, 'sources': 1, 'priority': priority, 'available': True}
def out(*profiles): return {'type': 'x', 'availability': 'availability unknown', 'profiles': list(profiles)}
if args == ['--format=json', 'info']:
    print(json.dumps({'default_sink_name': 'bluez_output.1' if state['bluetooth'] else name}))
elif args == ['--format=json', 'list', 'cards']:
    print(json.dumps([{'name': 'alsa_card.phone', 'active_profile': state['profile'], 'profiles': {
        'off': {'sinks': 0, 'sources': 0, 'priority': 0, 'available': True},
        'Voice Call (Earpiece, Mic)': profile(9300), 'Voice Call (Mic, Speaker)': profile(9200),
        'HiFi (Mic, Speaker)': profile(8200), 'HiFi (Earpiece, Mic)': profile(8150), 'pro-audio': profile(1)},
        'ports': {'[Out] Speaker': out('Voice Call (Mic, Speaker)', 'HiFi (Mic, Speaker)'),
            '[In] Headset': out('HiFi (Mic, Speaker)', 'HiFi (Earpiece, Mic)'),
            '[Out] Earpiece': out('Voice Call (Earpiece, Mic)', 'HiFi (Earpiece, Mic)')}},
        {'name': 'bluez_card.1', 'active_profile': 'off', 'profiles': [], 'ports': []}]))
elif args == ['--format=json', 'list', 'sinks']:
    sinks = [{'name': name, 'description': '(null)', 'active_port': '[Out] ' + port,
        'properties': {'device.name': 'alsa_card.phone'}, 'volume': {'front-left': {'value': state[port]}},
        'ports': [{'name': '[Out] ' + port, 'availability': 'availability unknown'}]}]
    if state['bluetooth']: sinks.append({'name': 'bluez_output.1', 'description': 'Buds', 'active_port': None,
        'properties': {'device.name': 'bluez_card.1'}, 'volume': {'mono': {'value': 100}}, 'ports': []})
    print(json.dumps(sinks))
elif args == ['list', 'sinks']:
    print('Sink #1\n\tState: IDLE\n\tName: %s\n\tDescription: Встроенное аудио %s' % (name, port))
else:
    if args[0] == 'set-card-profile' and args[1] == 'alsa_card.phone':
        state['profile'] = args[2]
        open(root + '/profiles', 'a').write(args[2] + '\n')
    elif args[0] == 'set-sink-volume' and args[1] == name: state[port] = int(args[2])
    else: sys.exit(1)
    json.dump(state, open(path + '.new', 'w'))
    os.replace(path + '.new', path)
    try:
        fd = os.open(root + '/events', os.O_WRONLY | os.O_NONBLOCK)
        os.write(fd, b'change\n')
        os.close(fd)
    except OSError: pass
)python";
  g_assert_true(g_file_set_contents(script.c_str(), code, -1, nullptr));
  const auto state = directory + "/card.json";
  const auto has = [&](const char *text) { return Read(state).find(text) != std::string::npos; };
  const auto pactl = [&](const char *command, const char *target, const char *value) {
    auto *process = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, nullptr, script.c_str(), command, target, value, nullptr);
    g_assert_nonnull(process);
    g_assert_true(g_subprocess_wait_check(process, nullptr, nullptr));
    g_object_unref(process);
  };
  const char initial[] = R"json({"profile": "HiFi (Mic, Speaker)", "Speaker": 37483, "Earpiece": 20000, "bluetooth": false})json";
  g_assert_true(g_file_set_contents(state.c_str(), initial, -1, nullptr));
  const auto volumes = directory + "/card-volumes.ini";
  {
    AudioRoute route([] {}, volumes);
    const auto at = [&](AudioRoute::Kind kind) {
      return !route.busy() && route.current() && route.current()->kind == kind && !route.current()->sink.empty();
    };
    route.begin(false);
    Wait([&] { return at(AudioRoute::Kind::Earpiece) && has("\"Earpiece\": 52428"); });
    g_assert_cmpuint(route.outputs().size(), ==, 2);
    g_assert_true(has("HiFi (Earpiece, Mic)"));
    // The name OpenAL knows the sink by, which pactl's JSON can't carry.
    g_assert_cmpstr(route.current()->device.c_str(), ==, "Встроенное аудио Earpiece");
    g_assert_true(route.current()->name.empty());
    pactl("set-sink-volume", "alsa_output.phone.HiFi__Earpiece__sink", "30000");
    Wait([&] { return Read(volumes).find("Out-Earpiece=30000") != std::string::npos; });
    // The loudspeaker stays chosen although the default sink changes with the profile.
    route.select("alsa_card.phone/[Out] Speaker");
    Wait([&] { return at(AudioRoute::Kind::Speaker); });
    g_assert_true(has("HiFi (Mic, Speaker)") && has("\"Speaker\": 37483") && has("\"Earpiece\": 20000"));
    g_assert_cmpstr(route.current()->device.c_str(), ==, "Встроенное аудио Speaker");
    pactl("set-sink-volume", "alsa_output.phone.HiFi__Speaker__sink", "50000");
    Wait([&] { return Read(volumes).find("Out-Speaker=50000") != std::string::npos; });
    route.select("alsa_card.phone/[Out] Earpiece");
    Wait([&] { return at(AudioRoute::Kind::Earpiece) && has("\"Earpiece\": 30000"); });
    g_assert_true(has("\"Speaker\": 37483"));
    // Pressed twice before the card is done with the first change.
    route.select("alsa_card.phone/[Out] Speaker");
    route.select("alsa_card.phone/[Out] Earpiece");
    Wait([&] { return at(AudioRoute::Kind::Earpiece) && has("\"Earpiece\": 30000"); });
    g_assert_true(has("HiFi (Earpiece, Mic)"));
    route.end();
    Wait([&] { return !route.busy(); });
    g_assert_true(has("HiFi (Mic, Speaker)") && has("\"Speaker\": 37483") && has("\"Earpiece\": 20000"));
  }
  // A video call starts on the loudspeaker: the card stays as it is.
  g_assert_cmpint(g_unlink((directory + "/profiles").c_str()), ==, 0);
  {
    AudioRoute route([] {}, volumes);
    route.begin(true);
    Wait([&] { return !route.busy() && route.current() && route.current()->kind == AudioRoute::Kind::Speaker; });
    g_assert_true(has("\"Speaker\": 50000"));
  }
  g_assert_true(has("\"Speaker\": 37483"));
  g_assert_true(Read(directory + "/profiles").empty());
  // Destroyed in a call: the profile and volume are back before the destructor returns.
  {
    auto route = std::make_unique<AudioRoute>([] {}, volumes);
    route->begin(false);
    Wait([&] { return !route->busy() && route->current() && !route->current()->sink.empty() && has("\"Earpiece\": 30000"); });
    route = nullptr;
    g_assert_true(has("HiFi (Mic, Speaker)") && has("\"Earpiece\": 20000"));
  }
  g_assert_true(Read(directory + "/profiles").find("Voice Call") == std::string::npos);
  // Bluetooth is the default output: the call starts there and the card isn't touched.
  g_assert_cmpint(g_unlink((directory + "/profiles").c_str()), ==, 0);
  g_assert_true(g_file_set_contents(state.c_str(),
      R"json({"profile": "HiFi (Mic, Speaker)", "Speaker": 37483, "Earpiece": 20000, "bluetooth": true})json", -1, nullptr));
  {
    AudioRoute route([] {}, volumes);
    route.begin(false);
    Wait([&] { return !route.busy() && route.current(); });
    g_assert_true(route.current()->kind == AudioRoute::Kind::Bluetooth);
    g_assert_cmpuint(route.outputs().size(), ==, 3);
    g_assert_true(Read(directory + "/profiles").empty());
    route.select("alsa_card.phone/[Out] Earpiece");
    Wait([&] { return !route.busy() && has("\"Earpiece\": 30000"); });
    g_assert_true(route.current()->kind == AudioRoute::Kind::Earpiece);
  }
  g_assert_true(has("HiFi (Mic, Speaker)"));
}
}

int main(int argc, char **argv) {
  g_test_init(&argc, &argv, nullptr);
  auto *temporary = g_dir_make_tmp("contrail-route-test-XXXXXX", nullptr);
  g_assert_nonnull(temporary);
  const auto directory = std::string(temporary);
  g_free(temporary);
  g_setenv("CONTRAIL_ROUTE_TEST_DIR", directory.c_str(), TRUE);
  g_setenv("PATH", (directory + ":" + g_getenv("PATH")).c_str(), TRUE);
  // A translated pactl subscription used to prevent noticing volume changes and new headsets.
  g_setenv("LC_ALL", "ru_RU.UTF-8", TRUE);
  const auto script = directory + "/pactl";
  const char code[] = R"python(#!/usr/bin/python3
import json, os, sys
root = os.environ['CONTRAIL_ROUTE_TEST_DIR']
path = root + '/state.json'
args = sys.argv[1:]
if args == ['subscribe']:
    fd = os.open(root + '/events', os.O_RDWR)
    open(root + '/monitor-locale', 'w').write(os.environ.get('LC_ALL', ''))
    for line in os.fdopen(fd):
        print("Event 'change' on sink #0", flush=True)
    sys.exit(0)
state = json.load(open(path))
if args == ['--format=json', 'info']:
    print(json.dumps({'default_sink_name': 'phone'}))
elif args == ['--format=json', 'list', 'cards']:
    print('[]')
elif args == ['--format=json', 'list', 'sinks']:
    print(json.dumps(state))
else:
    if os.path.exists(root + '/hang'):
        open(root + '/hung.pid', 'w').write(str(os.getpid()))
        import time
        time.sleep(600)
    if args[0] == 'set-sink-port': state[0]['active_port'] = args[2]
    elif args[0] == 'set-sink-volume': state[0]['volume']['mono']['value'] = int(args[2])
    else: sys.exit(1)
    json.dump(state, open(path + '.new', 'w'))
    os.replace(path + '.new', path)
    try:
        fd = os.open(root + '/events', os.O_WRONLY | os.O_NONBLOCK)
        os.write(fd, b'change\n')
        os.close(fd)
    except OSError: pass
)python";
  g_assert_true(g_file_set_contents(script.c_str(), code, -1, nullptr));
  g_assert_cmpint(g_chmod(script.c_str(), 0700), ==, 0);
  g_assert_cmpint(mkfifo((directory + "/events").c_str(), 0600), ==, 0);
  const char sinks[] = R"json([{"name":"phone","description":"Output","active_port":"output-speaker",
"properties":{},"volume":{"mono":{"value":15000}},"ports":[
{"name":"output-earpiece","availability":"available"},
{"name":"output-speaker","availability":"available"},
{"name":"output-headphones","availability":"not available"}]},
{"name":"sink.fake.sco","description":null,"active_port":null,"properties":{},"ports":[]}])json";
  g_assert_true(g_file_set_contents((directory + "/state.json").c_str(), sinks, -1, nullptr));
  {
    AudioRoute route([] {}, directory + "/volumes.ini");
    route.begin(false);
    Wait([&] { return !route.busy() && route.current() && route.current()->kind == AudioRoute::Kind::Earpiece; });
    g_assert_cmpuint(route.outputs().size(), ==, 2);
    Wait([&] { return !Read(directory + "/monitor-locale").empty(); });
    g_assert_true(Read(directory + "/monitor-locale") == "C");
    auto *command = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, nullptr, script.c_str(), "set-sink-volume", "phone", "30000", nullptr);
    g_assert_nonnull(command);
    g_assert_true(g_subprocess_wait_check(command, nullptr, nullptr));
    g_object_unref(command);
    Wait([&] { return Read(directory + "/volumes.ini").find("output-earpiece=30000") != std::string::npos; });
    route.select("phone/output-speaker");
    Wait([&] { return !route.busy(); });
    g_assert_true(Read(directory + "/state.json").find("15000") != std::string::npos);
    route.select("phone/output-earpiece");
    Wait([&] { return !route.busy(); });
    g_assert_true(Read(directory + "/state.json").find("30000") != std::string::npos);
    route.end();
    Wait([&] { return !route.busy(); });
    const auto restored = Read(directory + "/state.json");
    g_assert_true(restored.find("\"active_port\": \"output-speaker\"") != std::string::npos);
    g_assert_true(restored.find("15000") != std::string::npos);
  }
  // Destroyed in a call, as at quit: the port and volume come back before the destructor returns, right after
  // pactl is done.
  {
    auto route = std::make_unique<AudioRoute>([] {}, directory + "/volumes.ini");
    route->begin(false);
    Wait([&] { return !route->busy() && route->current() && route->current()->kind == AudioRoute::Kind::Earpiece; });
    g_assert_true(Read(directory + "/state.json").find("output-earpiece") != std::string::npos);
    const auto start = std::chrono::steady_clock::now();
    route = nullptr;
    const auto took = std::chrono::steady_clock::now() - start;
    g_assert_cmpint(std::chrono::duration_cast<std::chrono::milliseconds>(took).count(), <, 3000);
    const auto restored = Read(directory + "/state.json");
    g_assert_true(restored.find("\"active_port\": \"output-speaker\"") != std::string::npos);
    g_assert_true(restored.find("15000") != std::string::npos);
  }
  // pactl hangs while putting them back: the destructor gives up at its deadline and kills it.
  {
    auto route = std::make_unique<AudioRoute>([] {}, directory + "/volumes.ini");
    route->begin(false);
    Wait([&] { return !route->busy() && route->current() && route->current()->kind == AudioRoute::Kind::Earpiece; });
    g_assert_true(g_file_set_contents((directory + "/hang").c_str(), "", 0, nullptr));
    g_test_expect_message(nullptr, G_LOG_LEVEL_WARNING, "audio route: pactl did not finish");
    const auto start = std::chrono::steady_clock::now();
    route = nullptr;
    g_test_assert_expected_messages();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    g_test_message("a hanging pactl held the destructor for %lld ms", static_cast<long long>(took.count()));
    g_assert_cmpint(took.count(), >=, 4900);
    g_assert_cmpint(took.count(), <, 7000);
    const auto pid = Read(directory + "/hung.pid");
    g_assert_false(pid.empty());
    // Killed: gone, or a zombie until GLib reaps it.
    Wait([&] {
      const auto stat = Read("/proc/" + pid + "/stat");
      const auto state = stat.rfind(')');
      return stat.empty() || (state != std::string::npos && stat.compare(state, 3, ") Z") == 0);
    });
    g_unlink((directory + "/hang").c_str());
  }
  CardProfiles(directory);
  std::filesystem::remove_all(directory);
  g_print("audio-route-test: PASS\n");
}
