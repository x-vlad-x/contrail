"""String tables and translation call completeness checks."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
GTK_DIR = ROOT / "gtk-ui"
STRINGS_EN = GTK_DIR / "td/strings_en.inc"
STRINGS_OWN = GTK_DIR / "td/strings_own.inc"
STRINGS_OWN_PLURAL = GTK_DIR / "td/strings_own_plural.inc"
# Fractional quantities in td/message_text.cpp intentionally take the "other" form through Tr().
FRACTIONAL_OTHER_KEYS = {
    "lng_action_gram_transfer_amount",
    "lng_action_suggest_success_ton",
    "lng_action_proximity_distance_km",
}


def strip_comments(source: str) -> str:
    """Removes // and /* */ comments while preserving string and character literals."""
    out: list[str] = []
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
            out.append(c)
            i += 1
        elif c in "\"'":
            if c == '"' and re.search(r"(?<!\w)(?:u8|[uUL])?R$", source[max(0, i - 3):i]):
                close = source.index("(", i)
                delimiter = ")" + source[i + 1:close] + '"'
                end = source.index(delimiter, close) + len(delimiter)
            else:
                end = i + 1
                while end < n and source[end] not in (c, "\n"):
                    end += 2 if source[end] == "\\" else 1
                if end >= n or source[end] != c:
                    raise ValueError(f"unterminated literal at offset {i}")
                end += 1
            out.append(source[i:end])
            i = end
        else:
            out.append(c)
            i += 1
    return "".join(out)


def _decode_c_string(raw: str) -> str:
    return bytes(raw, "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


def _parse_c_tokens(text: str):
    """Yields token tuples: ('str', decoded), ('id', name), or ('sym', char)."""
    cleaned = strip_comments(text)
    i, n = 0, len(cleaned)
    while i < n:
        c = cleaned[i]
        if c.isspace():
            i += 1
            continue
        if c == '"':
            parts = []
            while i < n and cleaned[i] == '"':
                end = i + 1
                while end < n and cleaned[end] != '"':
                    end += 2 if cleaned[end] == "\\" else 1
                if end >= n:
                    raise ValueError("unterminated string literal")
                parts.append(_decode_c_string(cleaned[i + 1:end]))
                i = end + 1
                while i < n and cleaned[i].isspace():
                    i += 1
            yield ("str", "".join(parts))
            continue
        if c.isalpha() or c == "_":
            j = i + 1
            while j < n and (cleaned[j].isalnum() or cleaned[j] == "_"):
                j += 1
            yield ("id", cleaned[i:j])
            i = j
            continue
        yield ("sym", c)
        i += 1


def _parse_brace_group(tokens, idx):
    assert tokens[idx] == ("sym", "{"), f"expected '{{', got {tokens[idx]}"
    idx += 1
    items = []
    while idx < len(tokens) and tokens[idx] != ("sym", "}"):
        if tokens[idx] == ("sym", "{"):
            nested, idx = _parse_brace_group(tokens, idx)
            items.append(nested)
        elif tokens[idx][0] in {"str", "id"}:
            items.append(tokens[idx])
            idx += 1
        elif tokens[idx] == ("sym", ","):
            idx += 1
        else:
            raise ValueError(f"unexpected token in table: {tokens[idx]}")
    assert idx < len(tokens) and tokens[idx] == ("sym", "}"), "unclosed brace group"
    return items, idx + 1


def parse_inc_rows(path: Path) -> list:
    tokens = list(_parse_c_tokens(path.read_text(encoding="utf-8")))
    rows = []
    idx = 0
    while idx < len(tokens):
        if tokens[idx] == ("sym", "{"):
            row, idx = _parse_brace_group(tokens, idx)
            rows.append(row)
        elif tokens[idx] == ("sym", ","):
            idx += 1
        else:
            raise ValueError(f"unexpected top-level token in {path}: {tokens[idx]}")
    return rows


def load_builtin() -> tuple[list[str], dict[str, tuple[str, str | None]]]:
    keys = []
    table: dict[str, tuple[str, str | None]] = {}
    for row in parse_inc_rows(STRINGS_EN):
        assert len(row) == 3, f"expected 3 fields in {STRINGS_EN}: {row}"
        assert row[0][0] == "str" and row[1][0] == "str"
        key = row[0][1]
        value = row[1][1]
        if row[2] == ("id", "nullptr"):
            single = None
        else:
            assert row[2][0] == "str", f"unexpected single form in {STRINGS_EN}: {row[2]}"
            single = row[2][1]
        keys.append(key)
        table[key] = (value, single)
    return keys, table


def load_own_plain() -> tuple[list[str], dict[str, tuple[str, str, str]]]:
    keys = []
    table: dict[str, tuple[str, str, str]] = {}
    for row in parse_inc_rows(STRINGS_OWN):
        assert len(row) == 4 and all(cell[0] == "str" for cell in row), f"bad row in {STRINGS_OWN}: {row}"
        key, en, ru, uk = (cell[1] for cell in row)
        keys.append(key)
        table[key] = (en, ru, uk)
    return keys, table


def load_own_plural() -> tuple[list[str], dict[str, tuple[tuple[str, str], tuple[str, str, str], tuple[str, str, str]]]]:
    keys = []
    table = {}
    for row in parse_inc_rows(STRINGS_OWN_PLURAL):
        assert len(row) == 4 and row[0][0] == "str", f"bad row in {STRINGS_OWN_PLURAL}: {row}"
        key = row[0][1]
        en, ru, uk = row[1], row[2], row[3]
        assert isinstance(en, list) and len(en) == 2 and all(c[0] == "str" for c in en)
        assert isinstance(ru, list) and len(ru) == 3 and all(c[0] == "str" for c in ru)
        assert isinstance(uk, list) and len(uk) == 3 and all(c[0] == "str" for c in uk)
        keys.append(key)
        table[key] = (
            (en[0][1], en[1][1]),
            (ru[0][1], ru[1][1], ru[2][1]),
            (uk[0][1], uk[1][1], uk[2][1]),
        )
    return keys, table


def placeholders(text: str) -> set[str]:
    return set(re.findall(r"\{([a-zA-Z0-9_]+)\}", text))


def gtk_sources() -> list[Path]:
    return sorted(p for p in GTK_DIR.rglob("*") if p.suffix in {".cpp", ".hpp"})


def _read_call_args(source: str, open_paren: int) -> list[str]:
    """Splits a call's top-level argument expressions starting at '('."""
    args: list[str] = []
    depth_paren = 0
    depth_brace = 0
    depth_bracket = 0
    start = open_paren + 1
    i, n = open_paren, len(source)
    while i < n:
        c = source[i]
        if c in "\"'":
            if c == '"' and re.search(r"(?<!\w)(?:u8|[uUL])?R$", source[max(0, i - 3):i]):
                close = source.index("(", i)
                delim = ")" + source[i + 1:close] + '"'
                i = source.index(delim, close) + len(delim)
            else:
                i += 1
                while i < n and source[i] != c:
                    i += 2 if source[i] == "\\" else 1
                i += 1
            continue
        if c == "(":
            depth_paren += 1
        elif c == ")":
            depth_paren -= 1
            if depth_paren == 0:
                arg = source[start:i].strip()
                if arg:
                    args.append(arg)
                return args
        elif c == "{":
            depth_brace += 1
        elif c == "}":
            depth_brace -= 1
        elif c == "[":
            depth_bracket += 1
        elif c == "]":
            depth_bracket -= 1
        elif c == "," and depth_paren == 1 and depth_brace == 0 and depth_bracket == 0:
            args.append(source[start:i].strip())
            start = i + 1
        i += 1
    raise ValueError("unclosed function call")


def _extract_literal_keys(expr: str) -> list[str] | None:
    """Returns literal key(s) if expr is a string literal or ternary of two string literals."""
    lit = r'(?:"(?:[^"\\]|\\.)*"\s*)+'
    if re.fullmatch(lit, expr):
        return [_parse_c_tokens(expr).__next__()[1]]
    ternary = re.fullmatch(rf"[^?]+\?\s*({lit})\s*:\s*({lit})", expr, re.S)
    if ternary:
        return [
            _parse_c_tokens(ternary.group(1)).__next__()[1],
            _parse_c_tokens(ternary.group(2)).__next__()[1],
        ]
    return None


def _extract_arg_names(expr: str) -> set[str] | None:
    """Extracts top-level placeholder names from an initializer_list like '{{"name", value}, ...}'."""
    if not expr.startswith("{"):
        return None
    names: set[str] = set()
    depth_brace = 0
    depth_paren = 0
    i, n = 0, len(expr)
    while i < n:
        c = expr[i]
        if c in "\"'":
            if c == '"' and re.search(r"(?<!\w)(?:u8|[uUL])?R$", expr[max(0, i - 3):i]):
                close = expr.index("(", i)
                delim = ")" + expr[i + 1:close] + '"'
                i = expr.index(delim, close) + len(delim)
            else:
                i += 1
                while i < n and expr[i] != c:
                    i += 2 if expr[i] == "\\" else 1
                i += 1
            continue
        if c == "(":
            depth_paren += 1
        elif c == ")":
            depth_paren -= 1
        elif c == "{":
            depth_brace += 1
            if depth_brace == 2 and depth_paren == 0:
                m = re.match(r'\s*"([a-zA-Z0-9_]+)"\s*,', expr[i + 1:])
                if m:
                    names.add(m.group(1))
        elif c == "}":
            depth_brace -= 1
        i += 1
    return names


class StringsTest(unittest.TestCase):
    def test_no_hardcoded_translated_calls(self):
        hits = []
        for path in gtk_sources():
            cleaned = strip_comments(path.read_text(encoding="utf-8"))
            if re.search(r"\bTranslated\s*\(", cleaned):
                hits.append(str(path.relative_to(ROOT)))
        self.assertEqual(hits, [], f"Translated() calls remain in: {hits}")

    def test_builtin_table_complete_and_clean(self):
        keys, table = load_builtin()
        self.assertEqual(len(keys), len(set(keys)), "Duplicate keys in strings_en.inc")

        used_lng: set[str] = set()
        for path in gtk_sources():
            used_lng.update(re.findall(r"\blng_[a-z0-9_]+", path.read_text(encoding="utf-8")))
        present = set(table)
        self.assertEqual(sorted(used_lng - present), [], "Missing lng_ keys in strings_en.inc")
        self.assertEqual(sorted(present - used_lng), [], "Unused lng_ keys in strings_en.inc")

        _, own_plain = load_own_plain()
        for key in own_plain:
            if key.startswith("lng_"):
                self.assertIn(key, table, f"lng_ fallback {key} in strings_own.inc missing from strings_en.inc")

    def test_own_tables_complete_and_clean(self):
        plain_keys, plain = load_own_plain()
        plural_keys, plural = load_own_plural()
        self.assertEqual(len(plain_keys), len(set(plain_keys)), "Duplicate keys in strings_own.inc")
        self.assertEqual(len(plural_keys), len(set(plural_keys)), "Duplicate keys in strings_own_plural.inc")
        self.assertEqual(set(plain) & set(plural), set(), "Keys overlap between plain and plural own tables")

        for key, (en, ru, uk) in plain.items():
            self.assertTrue(en and ru and uk, f"Empty translation in strings_own.inc for {key}")
        for key, (en, ru, uk) in plural.items():
            self.assertTrue(all(en) and all(ru) and all(uk), f"Empty plural form in strings_own_plural.inc for {key}")

        used_own: set[str] = set()
        for path in gtk_sources():
            used_own.update(re.findall(r'"(contrail_[a-z0-9_]*[a-z0-9])"', strip_comments(path.read_text(encoding="utf-8"))))
        defined_own = {k for k in set(plain) | set(plural) if k.startswith("contrail_")}
        self.assertEqual(sorted(used_own - defined_own), [], "Missing contrail_ keys in own tables")
        self.assertEqual(sorted(defined_own - used_own), [], "Unused contrail_ keys in own tables")

    def test_placeholder_parity(self):
        _, plain = load_own_plain()
        for key, (en, ru, uk) in plain.items():
            expected = placeholders(en)
            self.assertEqual(placeholders(ru), expected, f"{key} ru placeholders differ from en")
            self.assertEqual(placeholders(uk), expected, f"{key} uk placeholders differ from en")

        _, plural = load_own_plural()
        for key, (en, ru, uk) in plural.items():
            forms = [*en, *ru, *uk]
            expected = placeholders(en[1])
            self.assertIn("count", expected, f"{key} lacks {{count}} placeholder")
            for form in forms:
                self.assertEqual(placeholders(form), expected, f"{key} form placeholders mismatch: {form!r}")

    def test_russian_strings_have_no_ukrainian_typos(self):
        _, plain = load_own_plain()
        _, plural = load_own_plural()
        entries = [(key, (ru,)) for key, (_en, ru, _uk) in plain.items()]
        entries.extend((key, ru) for key, (_en, ru, _uk) in plural.items())
        for key, forms in entries:
            for form in forms:
                self.assertNotRegex(form, r"[іїєґІЇЄҐ]", f"{key} ru contains Ukrainian letter: {form!r}")
                self.assertNotRegex(form, r"(?i)\bспробуйте\b", f"{key} ru contains Ukrainian word: {form!r}")

    def test_tr_and_trcount_usage(self):
        _, builtin = load_builtin()
        _, own_plain = load_own_plain()
        _, own_plural = load_own_plural()

        for path in gtk_sources():
            if path.name in {"strings.cpp", "strings.hpp"}:
                continue
            cleaned = strip_comments(path.read_text(encoding="utf-8"))
            for match in re.finditer(r"\b(Tr|TrCount)\s*\(", cleaned):
                fn = match.group(1)
                args = _read_call_args(cleaned, match.end() - 1)
                if not args:
                    continue
                keys = _extract_literal_keys(args[0])
                if not keys:
                    continue
                for key in keys:
                    if fn == "Tr":
                        in_plain = key in own_plain
                        in_builtin = key in builtin and (builtin[key][1] is None or key in FRACTIONAL_OTHER_KEYS)
                        self.assertTrue(in_plain or in_builtin, f"{path.name}: Tr({key!r}) is missing or plural")
                        template = own_plain[key][0] if in_plain else builtin[key][0]
                        if len(args) >= 2:
                            passed = _extract_arg_names(args[1])
                            if passed is not None:
                                self.assertEqual(passed, placeholders(template), f"{path.name}: Tr({key!r}) args mismatch")
                    else:
                        in_plural_own = key in own_plural
                        in_builtin_plural = key in builtin and builtin[key][1] is not None
                        self.assertTrue(in_plural_own or in_builtin_plural,
                                        f"{path.name}: TrCount({key!r}) is missing or not plural")
                        template = own_plural[key][0][1] if in_plural_own else builtin[key][0]
                        if len(args) >= 3:
                            passed = _extract_arg_names(args[2])
                            if passed is not None:
                                self.assertEqual(passed, placeholders(template) - {"count"},
                                                 f"{path.name}: TrCount({key!r}) args mismatch")


if __name__ == "__main__":
    unittest.main()
