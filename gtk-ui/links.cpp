#include "links.hpp"

#include <glib.h>

#include <algorithm>

namespace Contrail {
namespace {

[[nodiscard]] std::string Lowercase(std::string_view text) {
  auto result = std::string(text);
  for (auto &c : result) c = char(g_ascii_tolower(c));
  return result;
}

// Without "https://" or "http://".
[[nodiscard]] std::string_view WithoutScheme(std::string_view link) {
  for (const std::string_view scheme : {"https://", "http://"}) {
    if (link.starts_with(scheme)) return link.substr(scheme.size());
  }
  return link;
}

// What is left of an address to compare it with a text: "https://Example.org/" and "example.org" are one.
[[nodiscard]] std::string Comparable(std::string_view link) {
  const auto lower = Lowercase(link);
  auto result = std::string(WithoutScheme(lower));
  while (result.ends_with('/')) result.pop_back();
  return result;
}

// A host whose letters aren't all of its top-level domain's script: "аpple.com" with a Cyrillic "а", "примeр.рф"
// with a Latin "e". As Telegram Desktop tells them. `host` is as GLib gives it, in ASCII (punycode).
[[nodiscard]] bool LooksLikeAnother(const char *host) {
  if (g_hostname_is_ip_address(host)) return false;
  auto *unicode = g_hostname_to_unicode(host);
  if (!unicode) return true;
  const auto name = std::string(unicode);
  g_free(unicode);
  auto tld = std::string_view(name);
  while (tld.ends_with('.')) tld.remove_suffix(1);
  if (const auto dot = tld.rfind('.'); dot != std::string_view::npos) tld.remove_prefix(dot + 1);
  const auto latin = std::ranges::all_of(tld, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
  const auto script = latin ? G_UNICODE_SCRIPT_LATIN : g_unichar_get_script(g_utf8_get_char(tld.data()));
  for (const char *p = name.c_str(); *p; p = g_utf8_next_char(p)) {
    const auto c = g_utf8_get_char(p);
    if (c == '.' || c == '-' || (c >= '0' && c <= '9')) continue;
    if (latin ? c >= 0x80 : (c < 0x80 || g_unichar_get_script(c) != script)) return true;
  }
  return false;
}

// Characters that don't show, or show something else: controls, direction marks, zero widths, odd spaces.
[[nodiscard]] bool Invisible(gunichar c) {
  if (c < 0x20 || c == 0x7F) return true;
  if (c < 0x80) return false;
  switch (g_unichar_type(c)) {
    case G_UNICODE_CONTROL:
    case G_UNICODE_FORMAT:
    case G_UNICODE_UNASSIGNED:
    case G_UNICODE_PRIVATE_USE:
    case G_UNICODE_SURROGATE:
    case G_UNICODE_LINE_SEPARATOR:
    case G_UNICODE_PARAGRAPH_SEPARATOR:
    case G_UNICODE_SPACE_SEPARATOR: return true;
    default: return false;
  }
}

}  // namespace

bool IsTelegramLink(const std::string &href) {
  const auto lower = Lowercase(href);
  if (lower.starts_with("tg:")) return true;
  auto link = WithoutScheme(lower);
  if (link.starts_with("www.")) link.remove_prefix(4);
  for (const std::string_view host : {"t.me", "telegram.me", "telegram.dog"}) {
    if (link.starts_with(host) && (link.size() == host.size() || link[host.size()] == '/')) return true;
  }
  return false;
}

bool IsHiddenLink(std::string_view text, std::string_view url) {
  return Comparable(text) != Comparable(url);
}

bool IsSuspiciousLink(const std::string &url) {
  auto *uri = g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr);
  if (!uri) return true;  // What GLib can't read, a browser may read its own way.
  const auto scheme = Lowercase(g_uri_get_scheme(uri));
  if (scheme != "https" && scheme != "http" && scheme != "mailto" && scheme != "tel") {
    g_uri_unref(uri);
    return true;  // Another program opens it (file:, ssh:...).
  }
  const auto *host = g_uri_get_host(uri);
  const auto *user = g_uri_get_userinfo(uri);
  const auto result = (user && *user) || (host && *host && LooksLikeAnother(host));
  g_uri_unref(uri);
  return result;
}

std::string DisplayedLink(const std::string &url) {
  auto shown = std::string();
  if (g_utf8_validate(url.data(), gssize(url.size()), nullptr)) {
    shown = url;
  } else {
    auto *valid = g_utf8_make_valid(url.data(), gssize(url.size()));
    shown = valid;
    g_free(valid);
  }
  // An address GLib can't read may hide a look-alike host it can't put in punycode: nothing but ASCII shows.
  auto ascii = true;
  if (auto *uri = g_uri_parse(shown.c_str(), G_URI_FLAGS_NONE, nullptr)) {
    ascii = false;
    const auto *host = g_uri_get_host(uri);
    if (host && *host && LooksLikeAnother(host)) {
      // As DNS reads it: xn--pple-43d.com, not a look-alike of apple.com.
      auto *string = g_uri_to_string(uri);
      shown = string;
      g_free(string);
    }
    g_uri_unref(uri);
  }
  auto result = std::string();
  for (const char *p = shown.c_str(); *p; p = g_utf8_next_char(p)) {
    const auto *next = g_utf8_next_char(p);
    const auto c = g_utf8_get_char(p);
    if (!Invisible(c) && !(ascii && c >= 0x80)) {
      result.append(p, next);
      continue;
    }
    for (const char *byte = p; byte != next; ++byte) {
      char escaped[4];
      g_snprintf(escaped, sizeof(escaped), "%%%02X", unsigned(static_cast<unsigned char>(*byte)));
      result += escaped;
    }
  }
  return result;
}

bool LinkNeedsQuestion(const std::string &url, bool hidden) {
  return !IsTelegramLink(url) && (hidden || IsSuspiciousLink(url));
}

}  // namespace Contrail
