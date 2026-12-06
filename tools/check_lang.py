#!/usr/bin/env python3
"""Checks BluePug language files against the English one.

Usage: python3 tools/check_lang.py [assets/lang]

Reports, for every language: missing keys (they fall back to English), keys that
English doesn't have (typos), missing header fields, and strings whose {0}/{1}
placeholders differ from the English string. Exits with 1 if anything is wrong.
"""
import os
import re
import sys

HEADERS = ("@code", "@name", "@english", "@greeting", "@aliases", "@order")


def load(path):
    entries, headers = {}, {}
    with open(path, encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            line = raw.strip()
            if not line or line[0] in "#;":
                continue
            if "=" not in line:
                print(f"{path}:{n}: no '=' in line")
                continue
            key, val = (s.strip() for s in line.split("=", 1))
            target = headers if key.startswith("@") else entries
            if key in target:
                print(f"{path}:{n}: duplicate key {key}")
            target[key] = val
    return entries, headers


def placeholders(s):
    return sorted(set(re.findall(r"\{\d\}", s)))


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "assets", "lang")
    en, _ = load(os.path.join(folder, "en.lang"))
    bad = False
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".lang"):
            continue
        entries, headers = load(os.path.join(folder, name))
        missing = [k for k in en if k not in entries]
        extra = [k for k in entries if k not in en]
        heads = [h for h in HEADERS if h not in headers]
        ph = [k for k in en if k in entries and placeholders(en[k]) != placeholders(entries[k])]
        status = "ok" if not (missing or extra or heads or ph) else "PROBLEMS"
        print(f"{name}: {len(entries)}/{len(en)} strings, {status}")
        for title, items in (("missing", missing), ("unknown", extra), ("headers", heads), ("placeholders", ph)):
            if items:
                bad = True
                print(f"  {title}: {', '.join(items)}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
