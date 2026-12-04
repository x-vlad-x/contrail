#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Contrail {

// GTK before 4.20 knows no media queries: the "prefers-color-scheme: dark" blocks of style.css go into a second
// stylesheet that is added while libadwaita's style is dark. Returns {the rest, the dark rules}.
inline std::pair<std::string, std::string> SplitDarkRules(std::string_view css) {
  constexpr auto kDark = std::string_view("@media (prefers-color-scheme: dark) {");
  auto base = std::string(), dark = std::string();
  auto position = size_t(0);
  while (true) {
    const auto start = css.find(kDark, position);
    if (start == std::string_view::npos) {
      base += css.substr(position);
      break;
    }
    base += css.substr(position, start - position);
    auto i = start + kDark.size();
    const auto body = i;
    for (auto depth = 1; i < css.size() && depth > 0; ++i) {
      if (css[i] == '{') ++depth;
      else if (css[i] == '}') --depth;
    }
    dark += css.substr(body, i - 1 - body);
    dark += '\n';
    position = i;
  }
  return {base, dark};
}

// The tokens of style.css whose value never changes (lengths, radii, type, fixed colours) are written in place when the
// stylesheet is loaded. GTK keeps a property with var() as tokens and parses them again whenever it computes a style:
// after the tokens came (T-046), each new history row cost that much more, 25-40 ms of every frame while a chat opened
// on the FLX1s+ (2026-12-03). A token stays a variable when it follows the theme or the accent: defined again under a
// media query, or built on libadwaita's colours. Source keeps the tokens; only the loaded copy changes.
inline std::string InlineStaticTokens(std::string_view css) {
  struct Token {
    std::string value;
    int definitions = 0;
    bool top = false;
  };
  struct Block {
    size_t begin, end;
    bool top;
  };
  const auto trim = [](std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\n' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\t')) text.remove_suffix(1);
    return text;
  };
  const auto uncommented = [](std::string_view text) {
    auto out = std::string();
    for (auto i = size_t(0); i < text.size(); ++i) {
      if (text.substr(i, 2) == "/*") {
        const auto end = text.find("*/", i + 2);
        if (end == std::string_view::npos) break;
        i = end + 1;
      } else {
        out += text[i];
      }
    }
    return out;
  };
  // The ":root" blocks, at the top level and inside media queries.
  auto roots = std::vector<Block>();
  auto depth = 0;
  auto statement = size_t(0);
  for (auto i = size_t(0); i < css.size(); ++i) {
    if (css.substr(i, 2) == "/*") {
      const auto end = css.find("*/", i + 2);
      if (end == std::string_view::npos) break;
      i = end + 1;
      continue;
    }
    if (css[i] == '{') {
      if (trim(uncommented(css.substr(statement, i - statement))) == ":root") {
        const auto end = css.find('}', i + 1);
        if (end == std::string_view::npos) break;
        roots.push_back({i + 1, end, depth == 0});
        i = end;
        statement = end + 1;
        continue;
      }
      ++depth;
      statement = i + 1;
    } else if (css[i] == '}') {
      --depth;
      statement = i + 1;
    } else if (css[i] == ';') {
      statement = i + 1;
    }
  }
  auto tokens = std::map<std::string, Token, std::less<>>();
  const auto declarations = [&](const Block &block, auto &&each) {
    auto body = css.substr(block.begin, block.end - block.begin);
    while (!body.empty()) {
      const auto end = std::min(body.find(';'), body.size());
      each(body.substr(0, end));
      body.remove_prefix(std::min(end + 1, body.size()));
    }
  };
  for (const auto &block : roots) {
    declarations(block, [&](std::string_view text) {
      const auto declaration = uncommented(text);
      const auto colon = declaration.find(':');
      const auto name = trim(std::string_view(declaration).substr(0, colon));
      if (colon == std::string::npos || !name.starts_with("--")) return;
      auto &token = tokens[std::string(name)];
      ++token.definitions;
      token.top = token.top || block.top;
      token.value = std::string(trim(std::string_view(declaration).substr(colon + 1)));
    });
  }
  const auto fixed = [&](const std::string &name) {
    const auto i = tokens.find(name);
    return i != tokens.end() && i->second.definitions == 1 && i->second.top
        && i->second.value.find("var(") == std::string::npos;
  };
  // A token that only names another fixed one takes its value.
  for (auto changed = true; changed;) {
    changed = false;
    for (auto &[name, token] : tokens) {
      if (token.definitions != 1 || !token.top || !token.value.starts_with("var(--") || !token.value.ends_with(")")) {
        continue;
      }
      const auto other = token.value.substr(4, token.value.size() - 5);
      if (other != name && fixed(other)) {
        token.value = tokens[other].value;
        changed = true;
      }
    }
  }
  auto out = std::string();
  auto position = size_t(0);
  for (const auto &block : roots) {
    if (!block.top) continue;
    out += css.substr(position, block.begin - position);
    declarations(block, [&](std::string_view text) {
      const auto declaration = uncommented(text);
      const auto name = trim(std::string_view(declaration).substr(0, declaration.find(':')));
      if (!fixed(std::string(name)) && !trim(declaration).empty()) {
        out += text;
        out += ';';
      }
    });
    out += '\n';
    position = block.end;
  }
  out += css.substr(position);
  for (const auto &[name, token] : tokens) {
    if (!fixed(name)) continue;
    const auto reference = "var(" + name + ")";
    for (auto at = out.find(reference); at != std::string::npos; at = out.find(reference, at + token.value.size())) {
      out.replace(at, reference.size(), token.value);
    }
  }
  return out;
}

}  // namespace Contrail
