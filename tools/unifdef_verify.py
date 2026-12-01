#!/usr/bin/env python3
"""Removes SKYROADS_ENABLE_DEVELOPMENT_VERIFY code paths (macro value 0).

One-off maintenance tool kept for provenance: the development verifier was
the PortForge cold-replay / snapshot-import machinery built on the Forged
30 Hz harness timeline. Usage: python -I tools/unifdef_verify.py FILE...
"""
import re
import sys

MACRO = "SKYROADS_ENABLE_DEVELOPMENT_VERIFY"
IF_OURS = re.compile(r"^\s*#\s*if\s+" + MACRO + r"\s*$")
IFNDEF_OURS = re.compile(r"^\s*#\s*ifndef\s+" + MACRO + r"\s*$")
IF_ANY = re.compile(r"^\s*#\s*(if|ifdef|ifndef)\b")
ELSE = re.compile(r"^\s*#\s*else\b")
ELIF = re.compile(r"^\s*#\s*elif\b")
ENDIF = re.compile(r"^\s*#\s*endif\b")


def process(text):
    out = []
    stack = []  # entries: [ours, taking]
    def emitting():
        return all(taking for ours, taking in stack if ours)
    for line in text.splitlines(keepends=True):
        if IF_OURS.match(line) or IFNDEF_OURS.match(line):
            stack.append([True, False])
            continue
        if IF_ANY.match(line):
            stack.append([False, True])
            if emitting():
                out.append(line)
            continue
        if ELSE.match(line):
            if stack and stack[-1][0]:
                stack[-1][1] = not stack[-1][1]
                continue
            if emitting():
                out.append(line)
            continue
        if ELIF.match(line):
            if stack and stack[-1][0]:
                raise SystemExit("#elif on " + MACRO + " is not supported")
            if emitting():
                out.append(line)
            continue
        if ENDIF.match(line):
            ours = stack.pop()[0]
            if ours:
                continue
            if emitting():
                out.append(line)
            continue
        if emitting():
            out.append(line)
    if stack:
        raise SystemExit("unbalanced preprocessor blocks")
    return "".join(out)


for path in sys.argv[1:]:
    with open(path, encoding="utf-8") as f:
        src = f.read()
    result = process(src)
    if MACRO in result:
        # remaining non-directive uses (e.g. compile definitions) are reported
        for n, l in enumerate(result.splitlines(), 1):
            if MACRO in l:
                print(f"{path}:{n}: {l.strip()}")
    with open(path, "w", encoding="utf-8") as f:
        f.write(result)
    print(f"{path}: {len(src.splitlines())} -> {len(result.splitlines())} lines")
