#include "updates.hpp"

#include "account_context.hpp"
#include "accounts.hpp"
#include "app.hpp"
#include "chat_view.hpp"
#include "local_state.hpp"
#include "main_window.hpp"
#include "td/strings.hpp"
#include "test_hooks.hpp"

#include "contrail_app.h"
#include "contrail_version.h"

#include <gio/gio.h>
#include <gio/gunixfdlist.h>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

using UpdateCheck::Notice;

constexpr char kPortal[] = "org.freedesktop.portal.Flatpak";
constexpr char kPortalPath[] = "/org/freedesktop/portal/Flatpak";
constexpr char kMonitorInterface[] = "org.freedesktop.portal.Flatpak.UpdateMonitor";
// flatpak-portal's FLATPAK_SPAWN_FLAGS_LATEST_VERSION: the newest version installed, not the one running.
constexpr guint32 kSpawnLatestVersion = 1 << 1;
// The UpdateMonitor's Progress: its "status".
enum ProgressStatus { kRunning = 0, kEmpty = 1, kDone = 2, kError = 3 };
// Progress's "error" when the user said no to "Update the app?" (or did before: Flatpak keeps the answer and asks
// no more). Only the privacy settings (or Flatseal) allow it again.
constexpr char kUpdateNotAllowed[] = "org.freedesktop.DBus.Error.AccessDenied";
// The program inside a package: PREFIX/libexec/contrail/contrail, started by PREFIX/bin/contrail.
constexpr std::string_view kProgramInPrefix = "/libexec/contrail/contrail";
constexpr char kAptLists[] = "/var/lib/apt/lists";
// An update the portal says nothing more about for this long has failed: a download that moves tells every second.
constexpr unsigned kInstallSilence = 300;
// Before its first word the portal may be asking the user whether Contrail may update itself: longer.
constexpr unsigned kInstallFirstSilence = 1800;

[[nodiscard]] std::string ProgramPath() {
  g_autofree auto *path = g_file_read_link("/proc/self/exe", nullptr);
  return path ? std::string(path) : std::string();
}

[[nodiscard]] bool InFlatpak() {
  return g_file_test("/.flatpak-info", G_FILE_TEST_EXISTS);
}

// share/contrail/version beside libexec/contrail/contrail.
[[nodiscard]] std::string VersionFileOf(const std::string &program) {
  g_autofree auto *directory = g_path_get_dirname(program.c_str());
  g_autofree auto *path = g_build_filename(directory, "..", "..", "share", "contrail", "version", nullptr);
  return path;
}

// "Contrail 0.3.1-td.65 (test version on TDLib)": the second word; empty if the file can't be read.
[[nodiscard]] std::string VersionInFile(const std::string &file) {
  g_autofree char *contents = nullptr;
  if (!g_file_get_contents(file.c_str(), &contents, nullptr, nullptr)) return {};
  g_auto(GStrv) words = g_strsplit_set(contents, " \n", 3);
  return (words[0] && words[1] && *words[1]) ? std::string(words[1]) : std::string();
}

// `apt-cache policy PACKAGE`'s "Candidate:" as the build calls its version; empty for "(none)" or none at all.
[[nodiscard]] std::string CandidateIn(std::string_view policy) {
  constexpr std::string_view kCandidate = "Candidate:";
  const auto at = policy.find(kCandidate);
  if (at == std::string_view::npos) return {};
  auto value = policy.substr(at + kCandidate.size());
  value = value.substr(0, value.find('\n'));
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
  while (!value.empty() && (value.back() == ' ' || value.back() == '\r')) value.remove_suffix(1);
  if (value.empty() || value.front() == '(') return {};
  auto upstream = UpdateCheck::Upstream(value);
  if (const auto tilde = upstream.find('~'); tilde != std::string::npos) upstream[tilde] = '-';
  return upstream;
}

[[nodiscard]] std::vector<std::string> ProgramsToStartAgain(bool update);

[[nodiscard]] bool InCall() {
  return GetApp().accounts && GetApp().accounts->activeCall();
}

// What a restart the user didn't tap for would cut or bring up: null when nothing. A Flatpak update the user started
// restarts by itself once installed, unless the window was closed meanwhile (it would come back unasked), a voice
// message is being recorded, files are prepared to send or going, or an account is signing in; then the "restart"
// notice waits.
[[nodiscard]] const char *AutoRestartBlocker() {
  const auto &app = GetApp();
  if (!app.window || !app.window->widget()) return "no-window";
  if (InCall()) return "call";
  if (const auto context = app.window->accountContext(); context && context->recorder && context->recorder->active())
    return "recording";
  // Files or a pasted picture being prepared to send are only in memory: a restart would lose them.
  if (const auto chat = app.window->chatView(); chat && chat->hasAttachmentDraft()) return "attachments";
  if (app.accounts && app.accounts->attachmentDrafts()) return "attachments";
  return app.accounts ? app.accounts->restartBlocker() : nullptr;
}

// Spawn through Flatpak's portal: a new sandbox of this app from the newest version installed, with this instance's
// permissions and environment; this process's output goes on into the same place.
[[nodiscard]] bool SpawnNewestFlatpak() {
  GError *error = nullptr;
  auto *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (!bus) {
    g_warning("update: no session bus to start the new version: %s", error->message);
    g_error_free(error);
    return false;
  }
  // The new instance takes the application's name; a GApplication gives it up only once it is finalized. Messages on
  // one connection go in order, so it is free before the new instance starts.
  auto *released = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                               "org.freedesktop.DBus", "ReleaseName", g_variant_new("(s)", kAppId),
                                               G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
  if (released) {
    g_variant_unref(released);
  } else {
    g_message("update: the application's name stays until this process ends: %s", error->message);
    g_clear_error(&error);
  }
  auto *descriptors = g_unix_fd_list_new();
  GVariantBuilder map;
  g_variant_builder_init(&map, G_VARIANT_TYPE("a{uh}"));
  for (const auto fd : {STDOUT_FILENO, STDERR_FILENO}) {
    if (fcntl(fd, F_GETFD) == -1) continue;
    const auto handle = g_unix_fd_list_append(descriptors, fd, nullptr);
    if (handle >= 0) g_variant_builder_add(&map, "{uh}", guint32(fd), handle);
  }
  GVariantBuilder argv;
  g_variant_builder_init(&argv, G_VARIANT_TYPE("aay"));
  g_variant_builder_add_value(&argv, g_variant_new_bytestring("contrail"));
  auto *reply = g_dbus_connection_call_with_unix_fd_list_sync(
      bus, kPortal, kPortalPath, kPortal, "Spawn",
      g_variant_new("(^ay@aay@a{uh}@a{ss}u@a{sv})", "/", g_variant_builder_end(&argv), g_variant_builder_end(&map),
                    g_variant_new_array(G_VARIANT_TYPE("{ss}"), nullptr, 0), kSpawnLatestVersion,
                    g_variant_new_array(G_VARIANT_TYPE("{sv}"), nullptr, 0)),
      G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 10000, descriptors, nullptr, nullptr, &error);
  g_object_unref(descriptors);
  g_object_unref(bus);
  if (!reply) {
    g_warning("update: Flatpak's portal didn't start the new version: %s", error->message);
    g_error_free(error);
    return false;
  }
  guint32 pid = 0;
  g_variant_get(reply, "(u)", &pid);
  g_variant_unref(reply);
  g_message("update: the newest version started (process %u)", pid);
  return true;
}

}  // namespace

struct UpdateWatch::Portal {
  GDBusConnection *bus = nullptr;
  std::string monitor;  // The UpdateMonitor's object path, empty while there is none.
  guint signals[2] = {0, 0};  // Its UpdateAvailable and Progress.
  bool creating = false;
  guint again = 0;  // Asks for a monitor again after the portal went away.
};

UpdateWatch &UpdateWatch::Instance() {
  // Never destroyed: the portal's signals and the file monitors call it until the process ends.
  static auto *instance = new UpdateWatch();
  return *instance;
}

void UpdateWatch::start() {
  if (std::exchange(_started, true)) return;
  _program = ProgramPath();
  _versionFile = VersionFileOf(UpdateCheck::WithoutDeleted(_program));
  _running = VersionInFile(_versionFile);
  _runningFromFile = !_running.empty();
  // A build run from its folder has no version file: its own number.
  if (!_runningFromFile) _running = kContrailVersion;
  g_message("update: running %s%s", _running.c_str(), _runningFromFile ? "" : " (no version file)");
  if (InFlatpak()) {
    startFlatpak();
  } else {
    startPackage();
  }
}

std::string UpdateWatch::runningVersion() const {
  return _running.empty() ? std::string(kContrailVersion) : _running;
}

std::shared_ptr<void> UpdateWatch::watch(std::function<void()> changed) {
  auto holder = std::make_shared<std::function<void()>>(std::move(changed));
  _watchers.push_back(holder);
  return holder;
}

void UpdateWatch::changed() {
  std::erase_if(_watchers, [](const auto &watcher) { return watcher.expired(); });
  // A watcher may go (or come) while they are told.
  const auto watchers = _watchers;
  for (const auto &weak : watchers) {
    if (const auto watcher = weak.lock()) (*watcher)();
  }
}

void UpdateWatch::recompute() {
  const auto decision = UpdateCheck::Decide(_facts);
  if (decision.key != _key) {
    if (decision.notice == Notice::None) g_message("update: nothing new");
    else g_message("update: %s", decision.key.c_str());
    _view.failed = false;
    _view.denied = false;
  }
  _key = decision.key;
  _view.notice = decision.notice;
  _view.shown = UpdateCheck::Shown(decision, DismissedUpdate());
  _view.systemUpdates = _source == Source::Package && decision.notice == Notice::Available;
  _view.button = decision.notice == Notice::Installed
                 || (decision.notice == Notice::Available && (!_view.systemUpdates || _systemUpdatesAvailable));
  changed();
}

void UpdateWatch::dismiss() {
  if (_key.empty() || !_view.shown) return;
  SetDismissedUpdate(_key);
  g_message("update: closed for %s", _key.c_str());
  _view.shown = false;
  changed();
}

void UpdateWatch::act() {
  if (_view.notice == Notice::None || _view.installing) return;
  if (_view.notice == Notice::Installed) {
    restart();
    return;
  }
  switch (_source) {
    case Source::Flatpak:
      installFlatpak();
      break;
    case Source::Package:
      openSystemUpdates();
      break;
    case Source::Simulated:
#ifdef CONTRAIL_TEST_HOOKS
      _view.installing = true;
      _view.progress = -1;
      _view.failed = false;
      _view.denied = false;
      changed();
      g_timeout_add_once(200, [](gpointer) { Instance().progress(kRunning, 50, {}); }, nullptr);
      g_timeout_add_once(1500, [](gpointer) {
        auto &self = Instance();
        if (std::exchange(self._simulatedDenial, false)) {
          self.progress(kError, 0, "Application update not allowed", kUpdateNotAllowed);
          return;
        }
        if (std::exchange(self._simulatedFailure, false)) self.progress(kError, 0, "simulated failure");
        else self.progress(kDone, 100, {});
      }, nullptr);
#endif
      break;
    case Source::None:
      break;
  }
}

void UpdateWatch::restart() {
  // A restart would end the call.
  if (InCall()) {
    ShowToast(Tr("contrail_update_after_call"));
    return;
  }
  // Checked while the window is still there: once the application has quit, nothing could say it.
  if (!canRestart()) {
    g_warning("update: the new version can't be started from here");
    ShowToast(Tr("contrail_update_failed"));
    return;
  }
  // Nor a voice message being recorded or files going: tapped too (the automatic restart waits for these and more).
  if (const auto blocker = AutoRestartBlocker();
      blocker && (std::strcmp(blocker, "recording") == 0 || std::strcmp(blocker, "files") == 0)) {
    g_message("update: no restart while %s", blocker);
    ShowToast(Tr("contrail_update_after_busy"));
    return;
  }
  g_message("update: restarting into the new version");
  RestartIntoUpdate();
}

bool UpdateWatch::canRestart() const {
  if (InFlatpak()) return _portal && _portal->bus;
  return !ProgramsToStartAgain(true).empty();
}

// --- The Flatpak: Flatpak's portal.

void UpdateWatch::startFlatpak() {
  _source = Source::Flatpak;
  _facts.ordered = false;
  _portal = new Portal();
  g_bus_get(G_BUS_TYPE_SESSION, nullptr, [](GObject *, GAsyncResult *result, gpointer) {
    auto &self = Instance();
    GError *error = nullptr;
    self._portal->bus = g_bus_get_finish(result, &error);
    if (!self._portal->bus) {
      g_warning("update: no session bus, no update notices: %s", error->message);
      g_error_free(error);
      return;
    }
    self.createMonitor();
    // The monitor is the portal process's: one that ends (Flatpak updated, the portal replaced) takes it along.
    self._portalWatch = g_bus_watch_name_on_connection(self._portal->bus, kPortal, G_BUS_NAME_WATCHER_FLAGS_NONE,
        [](GDBusConnection *, const char *, const char *, gpointer) {
          auto &self = Instance();
          if (self._portal->monitor.empty() && !self._portal->creating) self.createMonitor();
        },
        [](GDBusConnection *, const char *, gpointer) { Instance().portalGone(); }, nullptr, nullptr);
  }, nullptr);
}

void UpdateWatch::portalGone() {
  auto &portal = *_portal;
  // Not started yet (it is started on demand): the monitor asked for meanwhile starts it.
  if (portal.monitor.empty()) return;
  g_message("update: Flatpak's portal went away: watching again once it is back");
  for (auto &id : portal.signals) {
    if (id) g_dbus_connection_signal_unsubscribe(portal.bus, std::exchange(id, 0));
  }
  portal.monitor.clear();
  _lateInstall = false;
  if (_view.installing) progress(kError, 0, "Flatpak's portal went away");
  // Asking starts it again, as the system does on demand.
  if (!portal.again) {
    portal.again = g_timeout_add_seconds_once(10, [](gpointer) {
      auto &self = Instance();
      self._portal->again = 0;
      if (self._portal->monitor.empty() && !self._portal->creating) self.createMonitor();
    }, nullptr);
  }
}

void UpdateWatch::createMonitor() {
  _portal->creating = true;
  GVariantBuilder options;
  g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string("contrail"));
  g_dbus_connection_call(_portal->bus, kPortal, kPortalPath, kPortal, "CreateUpdateMonitor",
                         g_variant_new("(a{sv})", &options), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, -1,
                         nullptr, [](GObject *source, GAsyncResult *result, gpointer) {
    auto &self = Instance();
    auto &portal = *self._portal;
    portal.creating = false;
    GError *error = nullptr;
    auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (!reply) {
      // An older Flatpak, or no portal at all: no notices, nothing else changes.
      g_message("update: Flatpak's portal doesn't watch for updates: %s", error->message);
      g_error_free(error);
      return;
    }
    const char *path = nullptr;
    g_variant_get(reply, "(&o)", &path);
    portal.monitor = path;
    g_variant_unref(reply);
    for (auto &id : portal.signals) {
      if (id) g_dbus_connection_signal_unsubscribe(portal.bus, std::exchange(id, 0));
    }
    const auto signal = [&](const char *member, GDBusSignalCallback callback) {
      return g_dbus_connection_signal_subscribe(portal.bus, kPortal, kMonitorInterface, member, portal.monitor.c_str(),
                                                nullptr, G_DBUS_SIGNAL_FLAGS_NONE, callback, nullptr, nullptr);
    };
    portal.signals[0] = signal("UpdateAvailable", [](GDBusConnection *, const char *, const char *, const char *,
                                                     const char *, GVariant *parameters, gpointer) {
      if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(a{sv})"))) return;
      g_autoptr(GVariant) info = g_variant_get_child_value(parameters, 0);
      auto &facts = Instance()._facts;
      const char *commit = nullptr;
      if (g_variant_lookup(info, "running-commit", "&s", &commit)) facts.running = commit;
      if (g_variant_lookup(info, "local-commit", "&s", &commit)) facts.installed = commit;
      if (g_variant_lookup(info, "remote-commit", "&s", &commit)) facts.available = commit;
      Instance().recompute();
    });
    portal.signals[1] = signal("Progress", [](GDBusConnection *, const char *, const char *, const char *,
                                              const char *, GVariant *parameters, gpointer) {
      if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(a{sv})"))) return;
      g_autoptr(GVariant) info = g_variant_get_child_value(parameters, 0);
      guint32 status = kRunning, percent = 0;
      const char *message = nullptr;
      const char *name = nullptr;
      g_variant_lookup(info, "status", "u", &status);
      g_variant_lookup(info, "progress", "u", &percent);
      g_variant_lookup(info, "error_message", "&s", &message);
      g_variant_lookup(info, "error", "&s", &name);
      Instance().progress(int(status), int(percent), message ? message : "", name ? name : "");
    });
    g_message("update: watching through Flatpak's portal");
  }, nullptr);
}

void UpdateWatch::installFlatpak() {
  if (!_portal || !_portal->bus || _portal->monitor.empty()) {
    g_warning("update: Flatpak's portal isn't watching, nothing to install with");
    return;
  }
  _view.installing = true;
  _view.progress = -1;
  _view.failed = false;
  _view.denied = false;
  _lateInstall = false;
  changed();
  g_message("update: installing %s", _facts.available.c_str());
  watchInstall();
  // The portal answers at once and tells the rest through Progress.
  g_dbus_connection_call(_portal->bus, kPortal, _portal->monitor.c_str(), kMonitorInterface, "Update",
                         g_variant_new("(s@a{sv})", "", g_variant_new_array(G_VARIANT_TYPE("{sv}"), nullptr, 0)),
                         nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
                         [](GObject *source, GAsyncResult *result, gpointer) {
    GError *error = nullptr;
    auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply) {
      g_variant_unref(reply);
      return;
    }
    Instance().progress(kError, 0, error->message);
    g_error_free(error);
  }, nullptr);
}

void UpdateWatch::waitForProgress(unsigned seconds) {
  if (_installTimeout) g_source_remove(_installTimeout);
  _installTimeout = g_timeout_add_seconds_once(seconds, [](gpointer) {
    auto &self = Instance();
    self._installTimeout = 0;
    self.progress(kError, 0, "Flatpak's portal stopped telling about it");
    // The portal may still finish it: told then, not lost.
    self._lateInstall = true;
  }, nullptr);
}

void UpdateWatch::watchInstall() {
  installFinished();
  // A portal that goes away meanwhile fails it at once (portalGone).
  waitForProgress(kInstallFirstSilence);
}

void UpdateWatch::installFinished() {
  if (_installTimeout) g_source_remove(std::exchange(_installTimeout, 0));
}

void UpdateWatch::progress(int status, int percent, const std::string &error, const std::string &errorName) {
  if (!_view.installing) {
    // An update given up on for its silence that the portal finished after all.
    if (!_lateInstall || status == kRunning) return;
    _lateInstall = false;
    if (status == kDone) {
      g_message("update: installed after all: the restart waits for a tap");
      if (!_facts.available.empty()) _facts.installed = _facts.available;
      recompute();
    } else {
      g_message("update: the update given up on ended (status %d): %s", status, error.c_str());
    }
    return;
  }
  const auto fail = [&](const std::string &why) {
    installFinished();
    _view.installing = false;
    _view.progress = -1;
    _view.failed = true;
    _view.denied = errorName == kUpdateNotAllowed;
    g_warning("update: %s not installed: %s%s", _facts.available.c_str(), why.c_str(),
              _view.denied ? " (not allowed in the privacy settings)" : "");
    // Told even if the notice was closed while it downloaded: the user started it.
    if (!_view.shown) {
      if (DismissedUpdate() == _key) SetDismissedUpdate("");
      _view.shown = true;
    }
    changed();
  };
  switch (status) {
    case kRunning:
      // Still moving: the silence starts again.
      waitForProgress(kInstallSilence);
      if (percent == _view.progress) return;
      _view.progress = percent;
      changed();
      return;
    case kEmpty:
      // Nothing to do: only right if another version than this one is installed already (by another program
      // meanwhile, as the portal told); otherwise what it told of isn't there to install.
      if (_facts.installed.empty() || _facts.installed == _facts.running) {
        fail("nothing to install, though " + _facts.available + " was told of (installed " + _facts.installed + ")");
        return;
      }
      installFinished();
      g_message("update: nothing to install, %s is installed already", _facts.installed.c_str());
      break;
    case kDone:
      installFinished();
      g_message("update: installed");
      if (!_facts.available.empty()) _facts.installed = _facts.available;
      break;
    default:
      fail(error);
      return;
  }
  _view.installing = false;
  _view.progress = -1;
  recompute();
  if (const auto blocker = AutoRestartBlocker()) {
    g_message("update: the restart waits for a tap (%s)", blocker);
    return;
  }
  restart();
}

// --- The DEB: the version file beside the program and apt's candidate.

void UpdateWatch::startPackage() {
  _package = UpdateCheck::PackageOfProgram(UpdateCheck::WithoutDeleted(_program));
  // A build run from its folder has nothing installed to watch.
  if (_package.empty()) return;
  _source = Source::Package;
  _facts.ordered = true;
  if (_runningFromFile) {
    _facts.running = _running;
    _facts.installed = _running;
  } else {
    // Unreadable at the start (dpkg replacing it that moment?): nothing to compare a version installed with, so no
    // notice for one; one out there is measured against what is installed.
    g_warning("update: %s unreadable at the start: no notice for a version installed", _versionFile.c_str());
  }
  // dpkg replaces the file by renaming a new one over it, as every file of the package.
  const auto watch = [this](const char *directory, unsigned seconds) {
    auto *file = g_file_new_for_path(directory);
    GError *error = nullptr;
    auto *monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, &error);
    g_object_unref(file);
    if (!monitor) {
      g_warning("update: %s isn't watched: %s", directory, error->message);
      g_error_free(error);
      return;
    }
    // Kept as long as the process runs, as this object.
    g_signal_connect(monitor, "changed", G_CALLBACK(+[](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, gpointer data) {
      Instance().checkPackageSoon(GPOINTER_TO_UINT(data));
    }), GUINT_TO_POINTER(seconds));
  };
  g_autofree auto *resources = g_path_get_dirname(_versionFile.c_str());
  // A package being installed changes many files in a row: once it is quiet.
  watch(resources, 5);
  // apt's lists change when the system looks for updates.
  watch(kAptLists, 30);
  // Opening the system's updates needs GNOME Software (or what takes its name).
  auto *application = g_application_get_default();
  auto *bus = application ? g_application_get_dbus_connection(application) : nullptr;
  if (!bus) {
    g_warning("update: no session bus: the system's updates can't be opened");
    checkPackageSoon(20);
    return;
  }
  g_dbus_connection_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                         "ListActivatableNames", nullptr, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
                         [](GObject *source, GAsyncResult *result, gpointer) {
    GError *error = nullptr;
    auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (!reply) {
      g_warning("update: the system's updates can't be opened: %s", error->message);
      g_error_free(error);
      return;
    }
    g_autofree const char **names = nullptr;
    g_variant_get(reply, "(^a&s)", &names);
    auto &self = Instance();
    self._systemUpdatesAvailable = names && g_strv_contains(names, "org.gnome.Software");
    g_variant_unref(reply);
    self.recompute();
  }, nullptr);
  // What the system already knows: after the start has settled.
  checkPackageSoon(20);
}

void UpdateWatch::checkPackageSoon(unsigned seconds) {
  if (_source != Source::Package) return;
  // Once things are quiet, but no later than the soonest asked for: apt touching its lists all the time doesn't put
  // off a package installed.
  const auto now = g_get_monotonic_time();
  const auto due = now + gint64(seconds) * G_USEC_PER_SEC;
  if (_checkSource && _checkDue < due && _checkFirst + gint64(60) * G_USEC_PER_SEC < due) return;
  if (_checkSource) {
    g_source_remove(_checkSource);
  } else {
    _checkFirst = now;
  }
  _checkDue = due;
  _checkSource = g_timeout_add_seconds_once(seconds, [](gpointer) {
    auto &self = Instance();
    self._checkSource = 0;
    self.checkPackage();
  }, nullptr);
}

void UpdateWatch::checkPackage() {
  // Unreadable for a moment while dpkg replaces it: what it said before stays.
  if (const auto installed = VersionInFile(_versionFile); !installed.empty()) _facts.installed = installed;
  recompute();
  // apt's lists may have changed while it ran: once more after it.
  if (_checking) {
    _recheck = true;
    return;
  }
  g_autofree auto *apt = g_find_program_in_path("apt-cache");
  if (!apt) {
    static auto told = false;
    if (!std::exchange(told, true)) g_message("update: no apt-cache: only a version installed is noticed");
    return;
  }
  auto *launcher = g_subprocess_launcher_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE
                                                              | G_SUBPROCESS_FLAGS_STDERR_PIPE));
  // Its words in English, whatever the system's language.
  g_subprocess_launcher_setenv(launcher, "LC_ALL", "C", TRUE);
  GError *error = nullptr;
  auto *process = g_subprocess_launcher_spawn(launcher, &error, apt, "policy", _package.c_str(), nullptr);
  g_object_unref(launcher);
  if (!process) {
    g_warning("update: apt-cache didn't start: %s", error->message);
    g_error_free(error);
    return;
  }
  _checking = true;
  // apt-cache reads local files: one that hangs (a lock, a broken list) is stopped rather than waited for forever.
  _aptProcess = process;
  _aptTimeout = g_timeout_add_seconds_once(60, [](gpointer) {
    auto &self = Instance();
    self._aptTimeout = 0;
    g_warning("update: apt-cache policy %s didn't end in 60 s: stopped", self._package.c_str());
    if (self._aptProcess) g_subprocess_force_exit(self._aptProcess);
  }, nullptr);
  g_subprocess_communicate_utf8_async(process, nullptr, nullptr, [](GObject *source, GAsyncResult *result, gpointer) {
    auto &self = Instance();
    self._checking = false;
    self._aptProcess = nullptr;
    if (self._aptTimeout) g_source_remove(std::exchange(self._aptTimeout, 0));
    if (std::exchange(self._recheck, false)) self.checkPackageSoon(1);
    auto *process = G_SUBPROCESS(source);
    g_autofree char *output = nullptr;
    g_autofree char *errors = nullptr;
    GError *error = nullptr;
    if (!g_subprocess_communicate_utf8_finish(process, result, &output, &errors, &error)) {
      g_warning("update: apt-cache policy %s: %s", self._package.c_str(), error->message);
      g_error_free(error);
    } else if (!g_subprocess_get_if_exited(process) || g_subprocess_get_exit_status(process) != 0) {
      g_auto(GStrv) lines = g_strsplit(errors ? errors : "", "\n", 2);
      g_warning("update: apt-cache policy %s failed: %s", self._package.c_str(), lines[0] ? lines[0] : "");
    } else {
      self._facts.available = CandidateIn(output ? output : "");
      self.recompute();
    }
    g_object_unref(process);
  }, nullptr);
}

void UpdateWatch::openSystemUpdates() {
  auto *application = g_application_get_default();
  auto *bus = application ? g_application_get_dbus_connection(application) : nullptr;
  if (!bus || !_systemUpdatesAvailable) return;
  g_message("update: opening the system's updates");
  GVariantBuilder parameter;
  g_variant_builder_init(&parameter, G_VARIANT_TYPE("av"));
  g_variant_builder_add(&parameter, "v", g_variant_new_string("updates"));
  g_dbus_connection_call(bus, "org.gnome.Software", "/org/gnome/Software", "org.freedesktop.Application",
                         "ActivateAction",
                         g_variant_new("(sav@a{sv})", "set-mode", &parameter,
                                       g_variant_new_array(G_VARIANT_TYPE("{sv}"), nullptr, 0)),
                         nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
                         [](GObject *source, GAsyncResult *result, gpointer) {
    GError *error = nullptr;
    auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply) {
      g_variant_unref(reply);
      return;
    }
    g_warning("update: the system's updates didn't open: %s", error->message);
    g_error_free(error);
    ShowToast(Tr("contrail_update_failed"));
  }, nullptr);
}

#ifdef CONTRAIL_TEST_HOOKS
void UpdateWatch::debugSimulate(const std::string &what) {
  const auto gap = what.find(' ');
  const auto verb = what.substr(0, gap);
  const auto version = gap == std::string::npos ? std::string() : what.substr(gap + 1);
  if (verb == "fail") {
    _simulatedFailure = true;
    return;
  }
  if (verb == "deny") {
    _simulatedDenial = true;
    return;
  }
  _source = Source::Simulated;
  _facts = {.running = _running, .installed = _running, .available = "", .ordered = true};
  if (verb == "available") _facts.available = version;
  else if (verb == "installed") _facts.installed = version;
  _view.installing = false;
  _view.progress = -1;
  recompute();
}
#endif

namespace {

std::vector<std::string> ProgramsToStartAgain(bool update) {
  auto result = std::vector<std::string>();
  const auto link = ProgramPath();
  if (link.empty()) return result;
  const auto path = UpdateCheck::WithoutDeleted(link);
  const auto executable = [](const std::string &file) {
    return g_file_test(file.c_str(), G_FILE_TEST_IS_REGULAR) && access(file.c_str(), X_OK) == 0;
  };
  // A package: the launcher sets up the resources of the version now installed, which may differ from this one's.
  if ((update || path != link) && std::string_view(path).ends_with(kProgramInPrefix)) {
    const auto launcher = path.substr(0, path.size() - kProgramInPrefix.size()) + "/bin/contrail";
    if (executable(launcher)) result.push_back(launcher);
  }
  // The program itself: this one, or the one installed over it (never the old one, whose libraries are gone).
  if (executable(path)) result.push_back(path);
  return result;
}

// Only the standard input, output and error go on into the program started: no database, socket or lock of this one.
void CloseOnExec() {
  auto *directory = opendir("/proc/self/fd");
  if (!directory) return;
  const auto own = dirfd(directory);
  while (const auto *entry = readdir(directory)) {
    const auto fd = std::atoi(entry->d_name);
    if (fd <= STDERR_FILENO || fd == own) continue;
    if (const auto flags = fcntl(fd, F_GETFD); flags != -1) fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
  }
  closedir(directory);
}

}  // namespace

bool StartProgramAgain(bool update) {
  const auto programs = ProgramsToStartAgain(update);
  if (programs.empty()) {
    g_warning("%s: no program to start: %s is gone", update ? "update" : "background", ProgramPath().c_str());
    return false;
  }
  CloseOnExec();
  for (const auto &program : programs) {
    // By its path, which the launcher finds its version by. Without arguments: a link given to the first start
    // would open again, and the window with it.
    char *const arguments[] = {const_cast<char *>(program.c_str()), nullptr};
    execv(program.c_str(), arguments);
    g_warning("%s: starting %s failed: %s", update ? "update" : "background", program.c_str(), g_strerror(errno));
  }
  return false;
}

bool StartUpdatedProgram() {
  if (InFlatpak()) return SpawnNewestFlatpak();
  return StartProgramAgain(true);
}

}  // namespace Contrail
