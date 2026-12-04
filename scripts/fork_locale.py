#!/usr/bin/env python3
"""Keeps this fork's Danish translation in step with upstream.

  python3 scripts/fork_locale.py          # repair, then regenerate the tables: scripts/i18n.py generate
  python3 scripts/fork_locale.py --check  # exit 1 when a repair is needed

Upstream owns locales/languages.json, the locale files and three tests that spell the language list
out. After a merge from upstream this script puts Danish back in the list (last, so upstream's menu
order stays), puts the fork's own strings (scripts/fork_strings.json) into every locale that lacks them
(in English where the fork has no translation), drops Danish strings upstream removed, and drops those
whose placeholders no longer match English, which then show in English until somebody translates them
again. Idempotent."""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCALES = ROOT / "locales"
CODE, NAME, ENGLISH = "da", "Dansk", "Danish"


def placeholders(text):
    return sorted(re.findall(r"\{([a-z0-9_]+)\}", text.replace("{{", "").replace("}}", "")))


def full(value):
    return value if isinstance(value, str) else value["full"]


def register(text):
    """languages.json with Danish as its last language, in the file's one-language-per-line style."""
    data = json.loads(text)
    if any(item.get("code") == CODE for item in data["languages"]):
        return text
    lines = text.rstrip("\n").split("\n")
    last = max(i for i, line in enumerate(lines) if '"code"' in line)
    indent = lines[last][: len(lines[last]) - len(lines[last].lstrip())]
    lines[last] = lines[last].rstrip().rstrip(",") + ","
    lines.insert(last + 1, f'{indent}{{"code": "{CODE}", "complete": false}}')
    return "\n".join(lines) + "\n"


def with_fork_strings(text, code, strings):
    """A locale file's text with the fork's missing strings first in "strings", in the file's own style."""
    have = json.loads(text)["strings"]
    missing = [key for key in strings if key not in have]
    if not missing:
        return text, []
    lines = text.split("\n")
    opening = next(i for i, line in enumerate(lines) if re.match(r'\s*"strings"\s*:\s*\{\s*$', line))
    following = lines[opening + 1]
    indent = following[: len(following) - len(following.lstrip())]
    added = [f'{indent}{json.dumps(key)}: {json.dumps(strings[key].get(code, strings[key]["en"]), ensure_ascii=False)},'
             for key in missing]
    return "\n".join(lines[: opening + 1] + added + lines[opening + 1:]), missing


def prune(danish, english):
    """Danish strings English still has, with the same placeholders. Returns (strings, dropped keys)."""
    kept, dropped = {}, []
    for key, value in danish.items():
        if key in english and all(placeholders(text) == placeholders(full(english[key]))
                                  for name, text in ([("full", value)] if isinstance(value, str) else value.items())
                                  if name in ("full", "short", "compact")):
            kept[key] = value
        else:
            dropped.append(key)
    return kept, dropped


# The tests that list every language: (file, pattern whose group 1 ends just before the closing bracket, addition).
LISTS = [
    ("test/test_i18n/test_i18n.cpp", r'(const char \*const codes\[\] = \{"en"[^}\n]*)\}', f', "{CODE}"'),
    ("test/test_i18n/test_i18n.cpp", r'(const char \*const names\[\] = \{"English"[^}\n]*)\}', f', "{NAME}"'),
    ("scripts/tests/test_i18n_tool.py", r'(self\.assertEqual\(\["en"[^\]\n]*)\]', f', "{CODE}"'),
    ("scripts/tests/test_font_pack.py", r'(header\), \["de"[^\]\n]*)\]', f', "{CODE}"'),
]


def listed(text, pattern, addition):
    def add(match):
        return match.group(0) if match.group(1).endswith(addition) else match.group(1) + addition + match.group(0)[-1]
    return re.sub(pattern, add, text, count=1)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true", help="report what a repair would change; write nothing")
    args = parser.parse_args(argv)
    changes = {}

    path = LOCALES / "languages.json"
    before = path.read_text(encoding="utf-8")
    after = register(before)
    if after != before:
        changes[path] = (after, "Danish registered")

    registered = changes[path][0] if path in changes else before
    strings = json.loads((ROOT / "scripts" / "fork_strings.json").read_text(encoding="utf-8"))
    for item in json.loads(registered)["languages"]:
        path = LOCALES / f"{item['code']}.json"
        before = path.read_text(encoding="utf-8")
        after, missing = with_fork_strings(before, item["code"], strings)
        if missing:
            changes[path] = (after, f"fork string(s) added: {', '.join(missing)}")

    path = LOCALES / f"{CODE}.json"
    before = changes[path][0] if path in changes else path.read_text(encoding="utf-8")
    document = json.loads(before)
    english_path = LOCALES / "en.json"
    english = json.loads(changes[english_path][0] if english_path in changes
                         else english_path.read_text(encoding="utf-8"))["strings"]
    document["strings"], dropped = prune(document["strings"], english)
    if dropped:
        changes[path] = (json.dumps(document, ensure_ascii=False, indent=4) + "\n",
                         f"{len(dropped)} string(s) dropped: {', '.join(dropped[:8])}")

    for name, pattern, addition in LISTS:
        path = ROOT / name
        if not path.exists():
            continue
        before = changes[path][0] if path in changes else path.read_text(encoding="utf-8")
        after = listed(before, pattern, addition)
        if after != before:
            changes[path] = (after, "language list")

    for path, (text, why) in changes.items():
        print(f"{path.relative_to(ROOT)}: {why}")
        if not args.check:
            path.write_text(text, encoding="utf-8")
    missing = [key for key in english if key not in document["strings"]]
    print(f"{CODE}: {len(document['strings'])} of {len(english)} strings translated"
          + (f"; in English: {', '.join(missing[:8])}{' ...' if len(missing) > 8 else ''}" if missing else ""))
    return 1 if args.check and changes else 0


if __name__ == "__main__":
    sys.exit(main())
