#!/usr/bin/env python3
"""Compare a PortForge oracle trace with a native skyroads-verify trace.

    python -I tools/oracle_compare.py ORACLE.jsonl NATIVE.jsonl [--fields ...]

ORACLE is the per-tick JSONL written by tools/oracle_trace.py (one object
per physics tick, state sampled after the tick at 1010:2AF9, or at 1010:241B
for the road-end exit).  NATIVE is `skyroads-verify trace --out` output
(SKYROADS_TRACE_V1; only "k":"tick" lines are used).  Ticks are aligned by
index: tick 0 is the first physics step of the game_body session in both.

Exit status 0 when every compared field matches on every common tick and
both traces have the same number of ticks; 1 otherwise.  The native
road-end tick is recorded after display_road_end zeroed z and Time, so z
and clock are not compared on a tick flagged road_end.  Under forged30 the
native `clock` (host Time during the tick) legitimately runs ahead on
two-tick frames; pass --fields without clock for that cadence.
"""
import argparse
import json
import sys

# oracle field -> native field
FIELDS = {
    "x": "x", "y": "y", "z": "z", "vx": "vx", "fuel": "fuel",
    "oxygen": "oxygen", "steering_angle": "ay", "vertical_velocity": "vz",
    "crash": "crash", "burning_time": "burning", "clock": "clock",
    "on_ground": "on_ground",
}


def load_jsonl(path, native):
    rows = []
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if native:
                if obj.get("k") == "tick":
                    rows.append(obj)
            elif "tick" in obj:
                rows.append(obj)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("oracle")
    parser.add_argument("native")
    parser.add_argument("--fields", nargs="*", default=list(FIELDS))
    parser.add_argument("--max-report", type=int, default=10)
    args = parser.parse_args()

    oracle = load_jsonl(args.oracle, native=False)
    native = load_jsonl(args.native, native=True)
    common = min(len(oracle), len(native))
    mismatches = []
    for index in range(common):
        o, n = oracle[index], native[index]
        if o["tick"] != index or n["tick"] != index:
            mismatches.append((index, "tick index", o["tick"], n["tick"]))
            continue
        for field in args.fields:
            nf = FIELDS[field]
            if field in ("z", "clock") and n.get("road_end"):
                continue
            if field not in o or nf not in n:
                continue
            if int(o[field]) != int(n[nf]):
                mismatches.append((index, field, o[field], n[nf]))
    count_ok = len(oracle) == len(native)
    for item in mismatches[: args.max_report]:
        print("MISMATCH tick=%d field=%s oracle=%s native=%s" % item)
    first = mismatches[0][0] if mismatches else None
    verdict = "PASS" if not mismatches and count_ok else "FAIL"
    print("%s oracle-compare oracle_ticks=%d native_ticks=%d compared_ticks=%d "
          "fields=%d mismatches=%d first_mismatch_tick=%s"
          % (verdict, len(oracle), len(native), common, len(args.fields),
             len(mismatches), "-" if first is None else first))
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
