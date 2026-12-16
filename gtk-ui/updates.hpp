// A new version of Contrail while this one runs: told as soon as it is known, installed and started on a tap.
//
// The Flatpak: Flatpak's portal (org.freedesktop.portal.Flatpak, UpdateMonitor) checks the app's own remote
// itself, as `flatpak update` would, and tells both a version out there and one installed while this one runs;
// Update installs it from inside the sandbox (the portal asks the user once whether the app may update itself), and
// the restart starts the newest version installed (Spawn with LATEST_VERSION). The portal checks every 30 minutes.
// The DEB: the version file beside the program tells a package installed over the running one; apt's candidate
// (`apt-cache policy`, from the lists the system already downloaded) a newer one in the repositories. Installing
// takes the administrator's rights, so the button opens the system's updates (GNOME Software) instead.
// Contrail itself asks nothing over the network for either; each flavour watches only its own app ID or package.
#pragma once

#include "update_check.hpp"

#include <gio/gio.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Contrail {

// What the update notice shows (UpdateBar).
struct UpdateView {
  UpdateCheck::Notice notice = UpdateCheck::Notice::None;
  bool shown = false;       // A notice the user hasn't closed for this version.
  bool installing = false;  // The Flatpak's update is downloading: `progress` percent, -1 until known.
  int progress = -1;
  bool failed = false;      // The last update didn't install: the button tries again.
  bool denied = false;      // Because the user said no to Flatpak's question: the bar says where to allow it.
  bool button = false;      // The button does something here.
  bool systemUpdates = false;  // Installing is the system's: the button opens its updates.
};

class UpdateWatch {
 public:
  static UpdateWatch &Instance();

  // Once, when the application has started (its D-Bus connection is there): what runs now, and the watch for this
  // flavour's packaging.
  void start();
  // The version this process was started as (share/contrail/version beside the program, read at the start: a
  // package installed over it later doesn't change it), "0.3.1-td.65" for a test build.
  [[nodiscard]] std::string runningVersion() const;

  [[nodiscard]] const UpdateView &view() const { return _view; }
  // `changed` runs on the main thread after every change of view() until the handle is dropped.
  [[nodiscard]] std::shared_ptr<void> watch(std::function<void()> changed);
  // Closes the notice until another version comes.
  void dismiss();
  // The button: installs what is out there and restarts into it, restarts into what is installed, or opens the
  // system's updates.
  void act();

#ifdef CONTRAIL_TEST_HOOKS
  // "available VERSION", "installed VERSION", "none", "fail" (the next update fails), "deny" (it is refused as
  // when the user said no to Flatpak's question): a version made up instead
  // of the real watch's, for tools/td-ui-test.sh.
  void debugSimulate(const std::string &what);
#endif

 private:
  enum class Source { None, Flatpak, Package, Simulated };

  UpdateWatch() = default;
  void startFlatpak();
  void createMonitor();
  void portalGone();
  void startPackage();
  void checkPackageSoon(unsigned seconds);
  void checkPackage();
  void installFlatpak();
  void progress(int status, int percent, const std::string &error, const std::string &errorName = {});
  void watchInstall();
  void waitForProgress(unsigned seconds);
  void installFinished();
  [[nodiscard]] bool canRestart() const;
  void openSystemUpdates();
  void restart();
  void recompute();
  void changed();

  Source _source = Source::None;
  std::string _running;
  std::string _program;  // The program's path as it was started.
  bool _runningFromFile = false;  // _running is the package's, not the build's own number.
  UpdateCheck::Facts _facts;
  UpdateView _view;
  std::string _key;  // The notice's (UpdateCheck::Decision::key), for dismiss().
  std::vector<std::weak_ptr<std::function<void()>>> _watchers;
  bool _started = false;

  // The Flatpak's.
  struct Portal;
  Portal *_portal = nullptr;  // Lives as long as the process.
  unsigned _installTimeout = 0;  // An update the portal stopped telling about fails after a while.
  bool _lateInstall = false;     // One given up on so, which the portal may still finish.
  unsigned _portalWatch = 0;     // The portal's name, as long as the process runs.

  // The DEB's.
  std::string _package;
  std::string _versionFile;
  bool _systemUpdatesAvailable = false;
  unsigned _checkSource = 0;
  long long _checkDue = 0;    // When it runs (monotonic microseconds).
  long long _checkFirst = 0;  // When the first change it waits for came.
  bool _checking = false;
  bool _recheck = false;  // A check asked for while apt-cache ran.
  GSubprocess *_aptProcess = nullptr;  // apt-cache while it runs (its callback holds it).
  unsigned _aptTimeout = 0;
#ifdef CONTRAIL_TEST_HOOKS
  bool _simulatedFailure = false;
  bool _simulatedDenial = false;
#endif
};

// Replaces this process with the program again, after the application has quit: by its own path, or for an update
// (`update`), or once a package upgrade replaced it (/proc/self/exe reads "... (deleted)", and the libraries beside it
// are the new version's too), by the launcher of the version installed. Returns only if nothing could be started,
// which the log tells.
[[nodiscard]] bool StartProgramAgain(bool update);

// After the application quit for an update (RestartIntoUpdate): starts the version installed in place of this
// process, which then exits. False, with the reason in the log, if it couldn't.
[[nodiscard]] bool StartUpdatedProgram();

}  // namespace Contrail
