#pragma once

// The names files are saved under in Downloads and Pictures: no GTK or Telegram here (tests/saved-name.cpp).

#include <glib.h>

#include <string>
#include <string_view>

namespace Contrail {

namespace SavedNameDetail {

// Characters that are invisible or reorder the text around them: a name with them may show an extension it doesn't
// have. Format characters (bidi controls, zero-width ones, tags) and the letters and marks that look blank.
[[nodiscard]] inline bool Hidden(gunichar c) {
  return c < 0x20 || (c >= 0x7F && c < 0xA0) || g_unichar_type(c) == G_UNICODE_FORMAT || c == 0x034F
         || c == 0x115F || c == 0x1160 || c == 0x17B4 || c == 0x17B5 || c == 0x180E || c == 0x2800 || c == 0x3164
         || c == 0xFFA0 || (c >= 0x2028 && c <= 0x2029) || (c >= 0xFE00 && c <= 0xFE0F)
         || (c >= 0xE0000 && c <= 0xE0FFF);
}

// Spaces of other widths read as a plain one.
[[nodiscard]] inline bool OtherSpace(gunichar c) {
  return c != ' ' && g_unichar_type(c) == G_UNICODE_SPACE_SEPARATOR;
}

// No dots or spaces at the ends: a leading dot hides the file or makes "." and "..".
[[nodiscard]] inline std::string Trim(const std::string &name) {
  const auto first = name.find_first_not_of(". ");
  if (first == std::string::npos) return {};
  return name.substr(first, name.find_last_not_of(". ") - first + 1);
}

[[nodiscard]] inline std::string Clean(std::string_view raw) {
  // A NUL ends the name, as it would for the file system.
  if (const auto nul = raw.find('\0'); nul != std::string_view::npos) raw = raw.substr(0, nul);
  // Only the last part of a path: "/" and "\" end the folders of whoever named it.
  const auto slash = raw.find_last_of("/\\");
  if (slash != std::string_view::npos) raw.remove_prefix(slash + 1);
  if (raw.empty()) return {};
  auto *valid = g_utf8_make_valid(raw.data(), gssize(raw.size()));
  auto result = std::string();
  for (const auto *p = valid; *p; p = g_utf8_next_char(p)) {
    const auto c = g_utf8_get_char(p);
    if (Hidden(c)) continue;
    if (OtherSpace(c)) {
      result += ' ';
      continue;
    }
    char buffer[6];
    result.append(buffer, std::size_t(g_unichar_to_utf8(c, buffer)));
  }
  g_free(valid);
  result = Trim(result);
  if (result.empty()) return {};
  // A file system name is at most 255 bytes, and " (12)" may be added; the extension is kept when it is short.
  constexpr auto kMaxBytes = std::size_t(200);
  if (result.size() > kMaxBytes) {
    const auto dot = result.rfind('.');
    const auto extension = (dot != std::string::npos && result.size() - dot <= 16) ? result.substr(dot)
                                                                                   : std::string();
    auto stem = result.substr(0, kMaxBytes - extension.size());
    // Not in the middle of a character.
    const char *end = nullptr;
    g_utf8_validate(stem.data(), gssize(stem.size()), &end);
    stem.resize(std::size_t(end - stem.data()));
    // The cut may end on a dot or a space again.
    stem = Trim(stem);
    if (stem.empty()) return {};
    result = stem + extension;
  }
  return result;
}

}  // namespace SavedNameDetail

// The name a received file is saved under. The sender chose it, so it is a plain name in the folder it is saved
// to: no folders, no hidden or reordering characters, not hidden itself; the fallback when nothing is left.
[[nodiscard]] inline std::string SavedFileName(std::string_view name, std::string_view fallback) {
  auto result = SavedNameDetail::Clean(name);
  if (result.empty()) result = SavedNameDetail::Clean(fallback);
  return result.empty() ? std::string("file") : result;
}

// "name.ext", or "name (1).ext" and on when that is taken, as 0.3.1 named them. The name is one SavedFileName gave.
[[nodiscard]] inline std::string UniqueSavePath(const std::string &directory, const std::string &name) {
  const auto dot = name.rfind('.');
  const auto stem = (dot == std::string::npos || dot == 0) ? name : name.substr(0, dot);
  const auto extension = (dot == std::string::npos || dot == 0) ? std::string() : name.substr(dot);
  // The copy never replaces a file (G_FILE_COPY_NONE): a name taken meanwhile, or one of the last tried, only fails.
  constexpr auto kTries = 10000;
  auto result = std::string();
  for (auto index = 0; index < kTries; ++index) {
    const auto candidate = index ? stem + " (" + std::to_string(index) + ")" + extension : name;
    auto *path = g_build_filename(directory.c_str(), candidate.c_str(), nullptr);
    result = path;
    g_free(path);
    // A link that leads nowhere takes the name too.
    if (!g_file_test(result.c_str(), GFileTest(G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))) break;
  }
  return result;
}

}  // namespace Contrail
