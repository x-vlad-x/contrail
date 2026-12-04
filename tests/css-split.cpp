// The stylesheet's dark rules for GTK before 4.20 (gtk-ui/css_split.hpp), checked against style.css itself.
#include "css_split.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>

int main(int argc, char **argv) {
  using Contrail::SplitDarkRules;
  const auto [base, dark] = SplitDarkRules(
      "a { color: red; }\n@media (prefers-color-scheme: dark) {\n  a { color: blue; }\n  b { x: y; }\n}\nc { }\n");
  assert(base == "a { color: red; }\n\nc { }\n");
  assert(dark == "\n  a { color: blue; }\n  b { x: y; }\n\n");
  assert(SplitDarkRules("plain {}").first == "plain {}");
  assert(SplitDarkRules("plain {}").second.empty());

  std::ifstream file(argc > 1 ? argv[1] : "gtk-ui/style.css");
  std::stringstream css;
  css << file.rdbuf();
  const auto [rest, rules] = SplitDarkRules(css.str());
  assert(!rules.empty());
  assert(rest.find("@media") == std::string::npos);
  // Every brace stays paired on both sides.
  for (const auto &part : {rest, rules}) {
    auto depth = 0;
    for (const auto c : part) {
      depth += (c == '{') - (c == '}');
      assert(depth >= 0);
    }
    assert(depth == 0);
  }
  std::puts("CSS split for GTK before 4.20: passed");

  // Fixed tokens are written in place; those of the theme or of libadwaita stay variables.
  using Contrail::InlineStaticTokens;
  const auto sample = InlineStaticTokens(
      ":root {\n  /* sizes */\n  --a: 4px;\n  --b: var(--a);\n  --c: red;\n  --d: var(--accent-color);\n}\n"
      "@media (prefers-color-scheme: dark) {\n  :root { --c: blue; }\n}\n"
      "x { margin: var(--a); padding: var(--b) var(--a); color: var(--c); background: var(--d); }\n");
  assert(sample.find("--a:") == std::string::npos && sample.find("--b:") == std::string::npos);
  assert(sample.find("margin: 4px; padding: 4px 4px;") != std::string::npos);
  assert(sample.find("color: var(--c);") != std::string::npos && sample.find("--c: red;") != std::string::npos);
  assert(sample.find("background: var(--d);") != std::string::npos && sample.find("--d: var(--accent-color);") != std::string::npos);
  assert(sample.find(":root { --c: blue; }") != std::string::npos);
  assert(InlineStaticTokens("plain {}") == "plain {}");

  const auto inlined = InlineStaticTokens(css.str());
  for (const auto *token : {"var(--space-", "var(--radius-", "var(--font-", "var(--emoji-", "var(--touch-size)",
                            "var(--glyph)", "var(--target-", "--space-m:", "--touch-size:"}) {
    assert(inlined.find(token) == std::string::npos);
  }
  for (const auto *kept : {"var(--accent-bg-color)", "var(--bubble-fg)", "--bubble-fg:", "var(--live-color)"}) {
    assert(inlined.find(kept) != std::string::npos);
  }
  // Still one stylesheet: braces paired, the dark rules split as before.
  auto depth = 0;
  for (const auto c : inlined) {
    depth += (c == '{') - (c == '}');
    assert(depth >= 0);
  }
  assert(depth == 0);
  assert(SplitDarkRules(inlined).second.find("--bubble-fg: #ffffff") != std::string::npos);
  std::printf("CSS tokens written in place: %zu -> %zu bytes: passed\n", css.str().size(), inlined.size());
}
