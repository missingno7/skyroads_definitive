#!/usr/bin/env python3
"""Validate docs/accuracy/accuracy-report.json and print a summary table.

    python -I tools/accuracy_report.py [--check] [--ctest-dir BUILD] [--ctest-config CONFIG]
        [--ctest CTEST] [JSON]

Without --ctest-dir the test names are checked against the add_test /
skyroads_test registrations parsed from tests/CMakeLists.txt instead of
the live CTest listing.  Schema: docs/accuracy/README.md.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCHEMA = "skyroads-accuracy-report/1"
STATUSES = [
    "oracle-verified", "pixel-exact", "source-derived", "semantic-equivalent",
    "enhanced-presentation", "unverified", "known-discrepancy",
]
EVIDENCE_KINDS = {"test", "fixture", "doc", "source", "tool"}


def ctest_names(ctest, build_dir, config):
    command = [ctest, "--test-dir", build_dir, "--show-only=json-v1"]
    if config:
        # Multi-configuration generators list tests per configuration.
        command += ["-C", config]
    output = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    return {test["name"] for test in json.loads(output).get("tests", [])}


def cmake_names():
    names = set()
    text = open(os.path.join(ROOT, "tests", "CMakeLists.txt"), encoding="utf-8").read()
    for match in re.finditer(r"(?:skyroads_test\(|add_test\(NAME\s+)([A-Za-z0-9_${}.-]+)", text):
        names.add(match.group(1))
    return names


def name_registered(name, names):
    if name in names:
        return True
    # Names generated in foreach loops, e.g. verification_golden_${edition}_test.
    for pattern in names:
        if "${" in pattern:
            regex = "^" + re.sub(r"\\\$\\\{[^}]*\\\}", ".+", re.escape(pattern)) + "$"
            if re.match(regex, name):
                return True
    return False


def main():
    parser = argparse.ArgumentParser(description="SkyRoads accuracy report validator")
    parser.add_argument("json", nargs="?",
                        default=os.path.join(ROOT, "docs", "accuracy", "accuracy-report.json"))
    parser.add_argument("--check", action="store_true", help="fail on any problem")
    parser.add_argument("--ctest-dir")
    parser.add_argument("--ctest", default=shutil.which("ctest") or "ctest")
    parser.add_argument("--ctest-config", default="")
    args = parser.parse_args()

    errors, warnings = [], []
    with open(args.json, encoding="utf-8") as handle:
        report = json.load(handle)

    if report.get("schema") != SCHEMA:
        errors.append("schema must be %r" % SCHEMA)
    if report.get("statuses") != STATUSES:
        errors.append("statuses must equal the documented vocabulary")
    editions = set(report.get("editions", {})) | {"all"}

    live = None
    if args.ctest_dir:
        try:
            live = ctest_names(args.ctest, args.ctest_dir, args.ctest_config)
        except (OSError, subprocess.CalledProcessError, ValueError) as error:
            errors.append("cannot list CTest tests: %s" % error)
    declared = cmake_names()

    seen = set()
    counts = {status: 0 for status in STATUSES}
    rows = []
    for entry in report.get("entries", []):
        ident = entry.get("id", "?")
        where = "entry %s" % ident
        if ident in seen:
            errors.append("%s: duplicate id" % where)
        seen.add(ident)
        for key in ("subsystem", "behaviour", "status", "editions", "evidence"):
            if key not in entry:
                errors.append("%s: missing %s" % (where, key))
        status = entry.get("status")
        if status not in STATUSES:
            errors.append("%s: unknown status %r" % (where, status))
        else:
            counts[status] += 1
        for edition in entry.get("editions", []):
            if edition not in editions:
                errors.append("%s: unknown edition %r" % (where, edition))
        evidence = entry.get("evidence", [])
        if not evidence and status != "unverified":
            errors.append("%s: needs evidence" % where)
        if status == "known-discrepancy" and not entry.get("repro"):
            errors.append("%s: known-discrepancy needs a repro" % where)
        tests = 0
        for item in evidence:
            kind = item.get("kind")
            if kind not in EVIDENCE_KINDS:
                errors.append("%s: unknown evidence kind %r" % (where, kind))
                continue
            if kind == "test":
                tests += 1
                name = item.get("name", "")
                if live is not None:
                    if name not in live:
                        message = "%s: test %r is not registered in CTest" % (where, name)
                        (warnings if item.get("optional") else errors).append(message)
                elif not name_registered(name, declared):
                    errors.append("%s: test %r is not declared in tests/CMakeLists.txt" % (where, name))
            else:
                path = item.get("path", "")
                if not path or not os.path.exists(os.path.join(ROOT, path)):
                    errors.append("%s: %s path %r does not exist" % (where, kind, path))
        rows.append((ident, status or "?", ",".join(entry.get("editions", [])), tests))

    for claim in report.get("historical_claims", []):
        if claim.get("reproduced") not in (False, True):
            errors.append("historical claim %r: reproduced must be a boolean" % claim.get("claim"))
        if claim.get("reproduced") is True and not claim.get("test"):
            errors.append("historical claim %r: reproduced claims must name a test" % claim.get("claim"))

    width = max([len(r[0]) for r in rows] + [10])
    print("%-*s  %-21s  %5s  %s" % (width, "entry", "status", "tests", "editions"))
    for ident, status, eds, tests in rows:
        print("%-*s  %-21s  %5d  %s" % (width, ident, status, tests, eds))
    print()
    print("  ".join("%s=%d" % (status, counts[status]) for status in STATUSES))
    for warning in warnings:
        print("WARN", warning)
    for error in errors:
        print("ERROR", error)
    historical = len(report.get("historical_claims", []))
    verdict = "FAIL" if errors else "PASS"
    print("%s accuracy-report entries=%d historical_claims=%d errors=%d warnings=%d"
          % (verdict, len(rows), historical, len(errors), len(warnings)))
    return 1 if (errors and args.check) else 0


if __name__ == "__main__":
    sys.exit(main())
