// Telling a new version of Contrail from the one running (updates.cpp), without GLib or GTK, so that
// tests/update-check.cpp can check it alone.
#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace Contrail::UpdateCheck {

// dpkg's order of two versions' upstream parts (verrevcmp): "~" before everything, even the end, so that
// "0.6.0~td.5" comes before "0.6.0"; letters before other signs; runs of digits as numbers.
[[nodiscard]] inline int CompareDebian(std::string_view a, std::string_view b) {
  const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
  const auto order = [&](char c) {
    if (digit(c)) return 0;
    if (std::isalpha(static_cast<unsigned char>(c))) return int(static_cast<unsigned char>(c));
    if (c == '~') return -1;
    return c ? int(static_cast<unsigned char>(c)) + 256 : 0;
  };
  const auto at = [](std::string_view s, std::size_t i) { return i < s.size() ? s[i] : '\0'; };
  std::size_t i = 0, j = 0;
  while (i < a.size() || j < b.size()) {
    auto difference = 0;
    while ((i < a.size() && !digit(a[i])) || (j < b.size() && !digit(b[j]))) {
      const auto ac = order(at(a, i));
      const auto bc = order(at(b, j));
      if (ac != bc) return ac < bc ? -1 : 1;
      ++i;
      ++j;
    }
    while (at(a, i) == '0') ++i;
    while (at(b, j) == '0') ++j;
    while (digit(at(a, i)) && digit(at(b, j))) {
      if (!difference) difference = at(a, i) - at(b, j);
      ++i;
      ++j;
    }
    if (digit(at(a, i))) return 1;
    if (digit(at(b, j))) return -1;
    if (difference) return difference < 0 ? -1 : 1;
  }
  return 0;
}

// A package's version as apt lists it ("1:0.6.0~td.5-1") without its epoch and Debian revision: what
// tools/package.py made of the version the program was built as.
[[nodiscard]] inline std::string Upstream(std::string_view version) {
  if (const auto colon = version.find(':'); colon != std::string_view::npos) version.remove_prefix(colon + 1);
  if (const auto dash = version.rfind('-'); dash != std::string_view::npos) version = version.substr(0, dash);
  return std::string(version);
}

// The version a build calls itself ("0.6.0", "0.6.0-td.5") as its package's upstream part, as tools/package.py's
// deb_version() writes it: a test build's "-td" becomes "~td", which sorts before the release.
[[nodiscard]] inline std::string AsDebian(std::string_view version) {
  auto result = std::string(version);
  for (const auto *mark : {"-preview", "-rc", "-beta", "-alpha", "-td"}) {
    if (const auto at = result.find(mark); at != std::string::npos) {
      result[at] = '~';
      break;
    }
  }
  return result;
}

// Whether a version as a build calls itself sorts after another one.
[[nodiscard]] inline bool NewerVersion(std::string_view candidate, std::string_view than) {
  return CompareDebian(AsDebian(candidate), AsDebian(than)) > 0;
}

// The newest version of `package` (as a build calls itself) in an apt "Packages" list, for `architecture` or
// "all"; empty if the list doesn't have it.
[[nodiscard]] inline std::string NewestInPackages(std::string_view list, std::string_view package,
                                                  std::string_view architecture) {
  std::string newest;
  std::string_view name, arch, version;
  const auto finish = [&] {
    if (name == package && (arch == architecture || arch == "all") && !version.empty()) {
      const auto upstream = Upstream(version);
      if (newest.empty() || CompareDebian(upstream, newest) > 0) newest = upstream;
    }
    name = arch = version = {};
  };
  const auto field = [](std::string_view line, std::string_view key, std::string_view &value) {
    if (line.size() <= key.size() || line.substr(0, key.size()) != key || line[key.size()] != ':') return;
    value = line.substr(key.size() + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) {
      value.remove_suffix(1);
    }
  };
  while (!list.empty()) {
    const auto end = list.find('\n');
    const auto line = list.substr(0, end);
    list = end == std::string_view::npos ? std::string_view() : list.substr(end + 1);
    if (line.empty() || line == "\r") {
      finish();
      continue;
    }
    field(line, "Package", name);
    field(line, "Architecture", arch);
    field(line, "Version", version);
  }
  finish();
  // The list's upstream form back as the build calls itself: "~td" is "-td" there.
  if (const auto tilde = newest.find('~'); tilde != std::string::npos) newest[tilde] = '-';
  return newest;
}

// /proc/self/exe once the file was replaced (a package upgraded) reads "<path> (deleted)": the path without it.
[[nodiscard]] inline std::string WithoutDeleted(std::string path) {
  constexpr std::string_view kDeleted = " (deleted)";
  if (path.size() > kDeleted.size() && path.ends_with(kDeleted)) path.resize(path.size() - kDeleted.size());
  return path;
}

// The DEB's package from the program's path, /usr/lib/<package>/libexec/contrail/contrail; empty elsewhere.
[[nodiscard]] inline std::string PackageOfProgram(std::string_view path) {
  constexpr std::string_view kPrefix = "/usr/lib/", kSuffix = "/libexec/contrail/contrail";
  if (!path.starts_with(kPrefix) || !path.ends_with(kSuffix)) return {};
  if (path.size() <= kPrefix.size() + kSuffix.size()) return {};
  const auto name = path.substr(kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
  // Debian's package names: lower-case letters, digits, "+", "-" and ".", starting with a letter or digit (never an
  // option to apt-cache).
  const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
  if (!plain(name.front())) return {};
  for (const auto c : name) {
    if (!plain(c) && c != '+' && c != '-' && c != '.') return {};
  }
  return std::string(name);
}

enum class Notice {
  None,
  Available,  // A newer version is out and not installed yet.
  Installed,  // Another version is installed than the one running: a restart starts it.
};

// What is known about the versions: package versions (`ordered`, the DEB) or Flatpak commits, which only differ.
// Empty when unknown.
struct Facts {
  std::string running;
  std::string installed;
  std::string available;
  bool ordered = false;
};

struct Decision {
  Notice notice = Notice::None;
  std::string key;  // What a dismissal holds back: the same notice for the same version.
};

[[nodiscard]] inline Decision Decide(const Facts &facts) {
  // Whatever is installed now, older or newer, is what a restart runs: the program on disk is no longer this one.
  if (!facts.installed.empty() && !facts.running.empty() && facts.installed != facts.running) {
    return {Notice::Installed, "installed " + facts.installed};
  }
  const auto &base = facts.installed.empty() ? facts.running : facts.installed;
  if (!facts.available.empty() && !base.empty()
      && (facts.ordered ? NewerVersion(facts.available, base) : facts.available != base)) {
    return {Notice::Available, "available " + facts.available};
  }
  return {};
}

// A notice the user closed comes back only for another version (or once that version is installed).
[[nodiscard]] inline bool Shown(const Decision &decision, std::string_view dismissed) {
  return decision.notice != Notice::None && decision.key != dismissed;
}

}  // namespace Contrail::UpdateCheck
