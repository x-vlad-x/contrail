"""The system log carries no private content: coordinates, search queries, names, texts, numbers, paths.

GLib's messages and warnings reach the journal on every phone. What the user typed, where they are and whom they
talk to may be logged only behind the debug switch: in a function made for debugging (its name says so), under a
CONTRAIL_DEBUG, DebugMode() or DebugPerfEnabled() check, or with g_debug (shown only with G_MESSAGES_DEBUG).
Files of debug commands and of the scenario transport (made-up data, no account) are debugging as a whole.
TDLib's error texts go through LoggedErrorText (gtk-ui/td/request_errors.hpp).
"""
from pathlib import Path
import re
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / "gtk-ui"
SUFFIXES = {".cpp", ".hpp", ".h", ".c", ".inc"}

LOGGING = re.compile(r"\b(g_message|g_warning|g_info|g_critical|g_error|g_log|g_log_structured|g_printerr|g_print"
                     r"|printf|fprintf|puts|fputs|perror)\s*\(")
STREAMS = re.compile(r"\bstd::(cout|cerr|clog)\b")
GATE = r"(?:CONTRAIL_DEBUG|DebugPerfEnabled|DebugMode|ScenarioMode)\b"
# `if (!DebugMode())` is the other side of the switch.
NEGATED_GATE = r'!\s*(?:g_getenv\s*\(\s*")?' + GATE
# Words of an argument that name private content.
PRIVATE = {
    "lat", "lon", "latitude", "longitude", "coordinates", "query", "phone", "password", "secret", "code", "text",
    "title", "caption", "name", "names", "username", "address", "path", "uri", "url", "href", "body", "venue",
}
# The text of a TDLib error: it may quote what the user gave (a link).
PRIVATE_TOKENS = {"message_"}
# Calls whose result is private whatever they are passed.
PRIVATE_CALLS = {"FormatCoordinates"}
# Calls that take the private part out of what they are passed.
CLEANING_CALLS = {"LoggedErrorText"}
# Not private though their words are: the code of a TDLib or GLib error.
ALLOWED = {"code_", "code"}


def debug_file(path):
    name = path.name.lower()
    return "debug" in name or "scenario" in name


def strip(source):
    """Comments out, string and character literals emptied; line breaks kept for line numbers."""
    out = []
    i, n = 0, len(source)
    while i < n:
        c = source[i]
        if source.startswith("//", i):
            end = source.find("\n", i)
            i = n if end < 0 else end
        elif source.startswith("/*", i):
            end = source.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append("\n" * source.count("\n", i, end))
            i = end
        elif c == "'" and 0 < i < n - 1 and source[i - 1].isalnum() and source[i + 1].isalnum():
            out.append(c)  # A digit separator: 1'000.
            i += 1
        elif c in "\"'":
            if c == '"' and re.search(r"(?<!\w)(?:u8|[uUL])?R$", source[max(0, i - 3):i]):  # A raw string: R"x(...)x".
                close = source.index("(", i)
                delimiter = ")" + source[i + 1:close] + '"'
                end = source.index(delimiter, close) + len(delimiter)
            else:
                end = i + 1
                while end < n and source[end] not in (c, "\n"):
                    end += 2 if source[end] == "\\" else 1
                if end >= n or source[end] != c:
                    raise ValueError(f"line {source.count(chr(10), 0, i) + 1}: a literal that doesn't end")
                end += 1
            # The name of an environment variable stays: g_getenv("CONTRAIL_DEBUG").
            inner = source[i + 1:end - 1]
            out.append(c + (inner if re.fullmatch(r"[A-Z][A-Z0-9_]*", inner) else "\n" * inner.count("\n")) + c)
            i = end
        else:
            out.append(c)
            i += 1
    return "".join(out)


def words(identifier):
    """sourcePath -> source, path; _venuesQuery -> venues, query; first_name_ -> first, name."""
    return {part.lower() for part in re.findall(r"[A-Z]?[a-z]+|[A-Z]+(?![a-z])", identifier)}


def arguments(code, start):
    """The text inside the parentheses opened at `start`."""
    depth = 0
    for i in range(start, len(code)):
        if code[i] == "(":
            depth += 1
        elif code[i] == ")":
            depth -= 1
            if not depth:
                return code[start + 1:i]
    return code[start + 1:]


def private_words(args):
    found = set()
    position = 0
    while match := re.compile(r"[A-Za-z_]\w*").search(args, position):
        token = match.group(0)
        position = match.end()
        rest = args[position:]
        if rest.lstrip().startswith("("):  # A call: its name says nothing of what it returns.
            if token in PRIVATE_CALLS:
                found.add(token)
            elif token in CLEANING_CALLS:
                position += len(rest) - len(rest.lstrip()) + len(arguments(rest.lstrip(), 0)) + 2
            continue
        if token in PRIVATE_TOKENS:
            found.add(token)
        elif token.strip("_") not in ALLOWED:
            found |= words(token) & PRIVATE
    return found


def leaks(path):
    """(line, call, words) of each logging call outside the debug switch that is passed private content."""
    code = strip(path.read_text(encoding="utf-8"))
    headers = []  # What stands before each `{` open at this point.
    statement = 0  # Where the current statement starts.
    result = []
    i = 0
    while i < len(code):
        c = code[i]
        if c == "{":
            headers.append(code[statement:i])
            statement = i + 1
        elif c == "}":
            if headers:
                headers.pop()
            statement = i + 1
        elif c == ";":
            statement = i + 1
        elif (match := LOGGING.match(code, i)) and (i == 0 or not (code[i - 1].isalnum() or code[i - 1] in "_.>:")):
            found = private_words(arguments(code, match.end() - 1))
            gated = any(len(re.findall(GATE, text)) > len(re.findall(NEGATED_GATE, text))
                        for text in headers + [code[statement:i]])
            # A function made for debugging: debug(), debugState(), debugTapText()...
            in_debug = any(re.search(r"(?i:debug)\w*\s*\(", text) and not re.search(r"\b(if|while|for|switch)\s*\(", text)
                           for text in headers)
            if found and not gated and not in_debug:
                result.append((code.count("\n", 0, i) + 1, match.group(1), sorted(found)))
            i = match.end()
            continue
        i += 1
    return result


class LogPrivacyTest(unittest.TestCase):
    def test_no_private_content_outside_the_debug_switch(self):
        found = []
        for path in sorted(SOURCES.rglob("*")):
            if path.suffix not in SUFFIXES or debug_file(path):
                continue
            for line, call, private in leaks(path):
                found.append(f"{path.relative_to(ROOT)}:{line}: {call} with {', '.join(private)}")
        self.assertEqual(found, [], "logged without the debug switch:\n" + "\n".join(found))

    def test_no_standard_streams(self):
        found = [f"{path.relative_to(ROOT)}:{strip(path.read_text(encoding='utf-8')).count(chr(10), 0, m.start()) + 1}"
                 for path in sorted(SOURCES.rglob("*")) if path.suffix in SUFFIXES and not debug_file(path)
                 for m in STREAMS.finditer(strip(path.read_text(encoding="utf-8")))]
        self.assertEqual(found, [], "std::cout/cerr/clog bypass GLib's log: use g_message or g_debug")

    def check(self, code):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "sample.cpp"
            path.write_text(code)
            return [(line, private) for line, _, private in leaks(path)]

    def test_finds_what_reached_the_journal(self):
        self.assertEqual(self.check("""
void LocationPicker::sendVenuesRequest() {
  g_message("Location picker: places near %s \\"%s\\"", FormatCoordinates(_venuesAt->first, _venuesAt->second).c_str(),
            _venuesQuery.c_str());
}
void LiveLocations::update(Share &share, const GeoFix &fix) {
  if (!_store) return;
  g_message("Live locations: goes to %f", fix.lat);
}
void Login::submit() { g_warning("phone %s", _phone.c_str()); }
void Attach::save() { fprintf(stderr, "%s not written", sourcePath.c_str()); }
void Accounts::failed(const api::error &error) {
  constexpr auto kRepeat = 1'000;
  if (!DebugMode()) g_message("error %d: %s", int(error.code_), error.message_.c_str());
}
"""), [(3, ["FormatCoordinates", "query"]), (8, ["lat"]), (10, ["phone"]), (11, ["path"]), (14, ["message_"])])

    def test_a_literal_that_does_not_end_fails(self):
        with self.assertRaises(ValueError):
            self.check('void F() {\n  g_message("open: %s);\n  g_message("%s", text.c_str());\n}\n')

    def test_debug_switch_and_safe_values_pass(self):
        self.assertEqual(self.check("""
void LocationPicker::debug(const std::string &name, const std::string &rest) {
  if (name == "loc-venue") {
    g_message("Location picker: no place %s", rest.c_str());
  }
  g_message("Location picker: %s", _query.c_str());
}
std::string Accounts::debugState() const { g_message("%s", _phone.c_str()); return {}; }
void OpenPath(const std::string &path) {
  if (g_getenv("CONTRAIL_DEBUG")) {
    if (auto *uri = Uri(path)) g_message("open: %s", uri);
  }
  if (DebugPerfEnabled()) g_message("chat announced: %s", text.c_str());
  g_debug("Location picker: sending %s", FormatCoordinates(lat, lon).c_str());
  g_message("accounts: slot %d request error %d: %s", slot, int(error.code_), LoggedErrorText(error.message_).c_str());
  const auto raw = R"(text "name" ')";
  g_message("raw %s", raw);
  g_message("network: %s", KindName(kind));
  g_message("name=\\"%s\\" text", "literal");  // The format string and a comment: text, name.
}
"""), [])


if __name__ == "__main__":
    unittest.main()
