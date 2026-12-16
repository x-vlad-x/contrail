// Telling a new version from the running one (gtk-ui/update_check.hpp): versions in dpkg's order, apt's lists, the
// program's path, and which notice shows and comes back after it was closed.
#include "update_check.hpp"

#include <cassert>
#include <cstdio>

using namespace Contrail::UpdateCheck;

namespace {

void Versions() {
  // dpkg's own examples of its order.
  assert(CompareDebian("1.0", "1.0") == 0);
  assert(CompareDebian("1.0", "1.1") < 0);
  assert(CompareDebian("1.10", "1.9") > 0);
  assert(CompareDebian("1.0~rc1", "1.0") < 0);
  assert(CompareDebian("1.0~~", "1.0~") < 0);
  assert(CompareDebian("1.0a", "1.0") > 0);
  assert(CompareDebian("1.0+b", "1.0a") > 0);
  assert(CompareDebian("1.002", "1.2") == 0);
  // Contrail's: a test build sorts by its number, before its release.
  assert(NewerVersion("0.6.1", "0.6.0"));
  assert(NewerVersion("0.10.0", "0.9.9"));
  assert(!NewerVersion("0.6.0", "0.6.0"));
  assert(NewerVersion("0.6.0-td.12", "0.6.0-td.5"));
  assert(NewerVersion("0.6.0", "0.6.0-td.40"));
  assert(!NewerVersion("0.6.0-td.40", "0.6.0"));
  assert(NewerVersion("0.7.0-td.1", "0.6.0"));
  assert(AsDebian("0.6.0-td.5") == "0.6.0~td.5");
  assert(AsDebian("0.6.0") == "0.6.0");
  assert(Upstream("1:0.6.0~td.5-1") == "0.6.0~td.5");
  assert(Upstream("0.6.0-1") == "0.6.0");
  assert(Upstream("0.6.0") == "0.6.0");
}

void Packages() {
  constexpr auto kList =
      "Package: contrail\nArchitecture: arm64\nVersion: 0.5.1-1\nPriority: optional\n\n"
      "Package: contrail\nArchitecture: arm64\nVersion: 0.6.0-1\n\n"
      "Package: contrail\nArchitecture: amd64\nVersion: 9.0.0-1\n\n"
      "Package: contrail-td\nArchitecture: arm64\nVersion: 0.6.0~td.12-1\n\n"
      "Package: contrail-td\r\nArchitecture: arm64\r\nVersion: 0.6.0~td.9-1\r\n\r\n"
      "Package: contrail-tools\nArchitecture: all\nVersion: 2.0-1";
  assert(NewestInPackages(kList, "contrail", "arm64") == "0.6.0");
  assert(NewestInPackages(kList, "contrail", "amd64") == "9.0.0");
  assert(NewestInPackages(kList, "contrail-td", "arm64") == "0.6.0-td.12");
  // "all" counts for every architecture, and the last stanza needs no blank line after it.
  assert(NewestInPackages(kList, "contrail-tools", "arm64") == "2.0");
  assert(NewestInPackages(kList, "contrail", "riscv64").empty());
  assert(NewestInPackages("", "contrail", "arm64").empty());
  // A field's name only as the whole name: "Package-Type" is not "Package".
  assert(NewestInPackages("Package-Type: contrail\nArchitecture: arm64\nVersion: 1-1\n", "contrail", "arm64").empty());
}

void Paths() {
  assert(WithoutDeleted("/usr/lib/contrail/libexec/contrail/contrail (deleted)")
         == "/usr/lib/contrail/libexec/contrail/contrail");
  assert(WithoutDeleted("/app/libexec/contrail/contrail") == "/app/libexec/contrail/contrail");
  assert(WithoutDeleted(" (deleted)") == " (deleted)");
  assert(PackageOfProgram("/usr/lib/contrail/libexec/contrail/contrail") == "contrail");
  assert(PackageOfProgram("/usr/lib/contrail-td/libexec/contrail/contrail") == "contrail-td");
  assert(PackageOfProgram("/app/libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/usr/lib//libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/usr/lib/a/b/libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/home/me/build-td/x86_64/contrail").empty());
  // Only a Debian package's name: never an option or anything else for apt-cache.
  assert(PackageOfProgram("/usr/lib/-o/libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/usr/lib/Contrail/libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/usr/lib/con trail/libexec/contrail/contrail").empty());
  assert(PackageOfProgram("/usr/lib/contrail+x.1/libexec/contrail/contrail") == "contrail+x.1");
}

void Notices() {
  // The Flatpak's commits: they only differ.
  auto flatpak = Facts{.running = "aaa", .installed = "aaa", .available = "aaa"};
  assert(Decide(flatpak).notice == Notice::None);
  flatpak.available = "bbb";
  auto decision = Decide(flatpak);
  assert(decision.notice == Notice::Available && decision.key == "available bbb");
  flatpak.installed = "bbb";
  decision = Decide(flatpak);
  assert(decision.notice == Notice::Installed && decision.key == "installed bbb");
  // Installed wins over a still newer one out there: a restart comes first.
  flatpak.available = "ccc";
  assert(Decide(flatpak).notice == Notice::Installed);
  // Nothing known about the remote: only what is installed.
  assert(Decide(Facts{.running = "aaa", .installed = "aaa", .available = ""}).notice == Notice::None);
  assert(Decide(Facts{}).notice == Notice::None);

  // The DEB's versions sort: an older one in the lists is no news.
  auto deb = Facts{.running = "0.6.0", .installed = "0.6.0", .available = "0.5.1", .ordered = true};
  assert(Decide(deb).notice == Notice::None);
  deb.available = "0.6.1";
  assert(Decide(deb).notice == Notice::Available);
  // Installed but not yet running: whatever the direction, the program on disk is another one now.
  deb.installed = "0.6.1";
  assert(Decide(deb).notice == Notice::Installed);
  deb.installed = "0.5.1";
  assert(Decide(deb).notice == Notice::Installed);
  // The version installed unknown (its file unreadable for a moment): measured against the running one.
  assert(Decide(Facts{.running = "0.6.0", .installed = "", .available = "0.6.1", .ordered = true}).notice == Notice::Available);

  // Closed: hidden for that version, shown again for a newer one and once it is installed.
  const auto available = Decide(Facts{.running = "0.6.0", .installed = "0.6.0", .available = "0.6.1", .ordered = true});
  assert(Shown(available, ""));
  assert(!Shown(available, available.key));
  const auto newer = Decide(Facts{.running = "0.6.0", .installed = "0.6.0", .available = "0.6.2", .ordered = true});
  assert(Shown(newer, available.key));
  const auto installed = Decide(Facts{.running = "0.6.0", .installed = "0.6.1", .available = "", .ordered = true});
  assert(Shown(installed, available.key));
  assert(!Shown(installed, installed.key));
  assert(!Shown(Decision{}, ""));
}

}  // namespace

int main() {
  Versions();
  Packages();
  Paths();
  Notices();
  std::puts("update-check: ok");
  return 0;
}
