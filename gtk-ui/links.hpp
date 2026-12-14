#pragma once

// Where a link leads and whether to ask before it opens: no GTK or account here (tests/td/message-text-test.cpp).

#include <string>
#include <string_view>

namespace Contrail {

// Telegram's own links (t.me, telegram.me, telegram.dog, tg:).
[[nodiscard]] bool IsTelegramLink(const std::string &href);

// The text of a link doesn't show its address: only "https://", "http://", trailing slashes and the case of
// letters may differ.
[[nodiscard]] bool IsHiddenLink(std::string_view text, std::string_view url);

// Not where it seems to lead: a host mixing scripts ("аpple.com" with a Cyrillic "а"), a user before the host
// ("https://t.me@example.org"), a scheme other than http(s), mailto and tel, an address GLib can't read.
[[nodiscard]] bool IsSuspiciousLink(const std::string &url);

// The address as the question before it shows it: a look-alike host in punycode, invisible characters %-escaped
// (all but ASCII when GLib can't read the address).
[[nodiscard]] std::string DisplayedLink(const std::string &url);

// Opening the link asks first: the user hasn't seen where it leads (`hidden`: a text link saying something else, a
// bot's button or answer) or its address only looks like another. Never for Telegram's own, which open here.
[[nodiscard]] bool LinkNeedsQuestion(const std::string &url, bool hidden);

}  // namespace Contrail
