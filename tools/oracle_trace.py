#!/usr/bin/env python3
"""Headless PortForge oracle trace of the original SKYROADS.EXE.

Builds tools/oracle/verify_oracle_harness.cpp (into artifacts/oracle/harness/) against the
read-only skyroads_forged checkout (header-only PortForge + Forged native
roads_archive.hpp), runs the original EXE from the PortForge unpoisoned boot
snapshot with a scripted scancode timeline, and writes one JSON object per
36 Hz physics tick of the first gameplay session.

Nothing is written inside skyroads_forged: the asset tree is copied to
artifacts/oracle/work/assets (the guest may rewrite SKYROADS.CFG).

usage: python -I tools/oracle_trace.py [road01_cruise|road01_slalom|road01_jump|road01_steer_jump|demo_road00|all]
                                       [--forged DIR] [--rebuild] [--frames]
       python -I tools/oracle_trace.py --script FILE --road N --name NAME [--frames]

--frames also writes every displayed gameplay frame of the traced session to
artifacts/oracle/<scenario>.frames/ (see `skyroads-verify frames`).

--fixture writes the compact trace (SKYROADS_ORACLE_TRACE_V1) to
tests/expected/oracle/<scenario>.oracle.jsonl and, for --script, copies the script
next to it as <scenario>.input.txt. The frame hashes come from
`skyroads-verify frames --oracle-frames DIR --write FILE`.

--script plays a frame-indexed SKYROADS_INPUT_V1 script (as `skyroads-verify
--script` reads it) on road N, chosen with Down presses in level select.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "artifacts" / "oracle"
# Committed source (not part of the CMake build: it needs the PortForge headers).
HARNESS_SRC = ROOT / "tools" / "oracle" / "verify_oracle_harness.cpp"
HARNESS_EXE = OUT / "harness" / "oracle_trace_harness.exe"
WORK = OUT / "work"

# Scancodes (XT set 1): Enter 0x1C/0x9C, Up 0x48/0xC8.
MENU_TO_ROAD1 = [
    {"time_ms": 8000, "scancodes": [0x1C], "desc": "Enter down (skip intro)"},
    {"time_ms": 8150, "scancodes": [0x9C], "desc": "Enter up"},
    {"time_ms": 12000, "scancodes": [0x1C], "desc": "Enter down (main menu: Start!)"},
    {"time_ms": 12150, "scancodes": [0x9C], "desc": "Enter up"},
    {"time_ms": 16000, "scancodes": [0x1C], "desc": "Enter down (level select: default road)"},
    {"time_ms": 16150, "scancodes": [0x9C], "desc": "Enter up"},
]
FRAME_SCRIPT_LIMIT = 4000  # frames scheduled; the run stops at game_body return

# Level select: road N is N-1 Down presses below the default (playable level 0).
LEVEL_SELECT_MS = 16000
PRESS_STEP_MS = 300


def menu_to_road(road: int) -> tuple[list[dict], int]:
    """Intro skip, main menu Start, N-1 Down presses, Enter; returns (events, end_ms)."""
    ev = MENU_TO_ROAD1[:4]
    t = LEVEL_SELECT_MS
    for i in range(road - 1):
        ev.append({"time_ms": t, "scancodes": [0x50], "desc": f"Down down ({i + 1})"})
        ev.append({"time_ms": t + 100, "scancodes": [0xD0], "desc": "Down up"})
        t += PRESS_STEP_MS
    t += 1000
    ev.append({"time_ms": t, "scancodes": [0x1C], "desc": f"Enter down (level select: road {road})"})
    ev.append({"time_ms": t + 150, "scancodes": [0x9C], "desc": "Enter up"})
    return ev, t + 150


# SKYROADS_INPUT_V1 mask bits (src/tools/verify_engine.hpp) -> make codes
# (miscasm.asm Scancode table: Up 48h, Down 50h, Left 4Bh, Right 4Dh, Space 39h).
MASK_KEYS = [(0x01, 0x48), (0x02, 0x50), (0x04, 0x4B), (0x08, 0x4D), (0x10, 0x39)]


def parse_input_script(path: Path) -> list[int]:
    letters = {"U": 0x01, "D": 0x02, "L": 0x04, "R": 0x08, "J": 0x10}
    masks: list[int] = []
    header = False
    for raw in path.read_text().splitlines():
        line = raw.split("#", 1)[0].split()
        if not line:
            continue
        if not header:
            if line[0] != "SKYROADS_INPUT_V1":
                raise SystemExit(f"{path}: not SKYROADS_INPUT_V1")
            header = True
            continue
        if line[0] == "unit":
            if line[1] != "frame":
                raise SystemExit(f"{path}: only 'unit frame' maps onto the oracle's frames")
            continue
        count, tok = int(line[0]), line[1]
        if tok == "-":
            m = 0
        elif tok.lower().startswith("0x"):
            m = int(tok, 16)
        else:
            m = 0
            for c in tok.upper():
                m |= letters[c]
        masks.extend([m] * count)
    return masks


def script_events(masks: list[int]) -> list[dict]:
    """Key changes per displayed frame; frames past the script read no input."""
    ev = []
    prev = 0
    for f, m in enumerate(masks + [0]):
        if m == prev:
            continue
        codes = [k | 0x80 for bit, k in MASK_KEYS if prev & bit and not m & bit]
        codes += [k for bit, k in MASK_KEYS if m & bit and not prev & bit]
        ev.append(frame_event(f, codes, f"mask {prev:#04x} -> {m:#04x}"))
        prev = m
    return ev


def script_scenario(path: Path, road: int, extra_frames: int = 400) -> dict:
    masks = parse_input_script(path)
    menu, end_ms = menu_to_road(road)
    frames = len(masks) + extra_frames
    return {
        "description": f"Road {road} via menu ({road - 1} Down presses), then the frame-indexed "
                       f"input script {path.name} ({len(masks)} frames). Traced until the first "
                       "game_body return.",
        "events": menu + script_events(masks),
        "max_ms": end_ms + 6000 + frames * 1000 // 36 * 2,
        "road": road,
        "script": str(path),
        "intended": lambda f, masks=masks: {
            "in_throttle": (1 if (masks[f] if f < len(masks) else 0) & 0x01 else 0)
                           - (1 if (masks[f] if f < len(masks) else 0) & 0x02 else 0),
            "in_steer": (1 if (masks[f] if f < len(masks) else 0) & 0x08 else 0)
                        - (1 if (masks[f] if f < len(masks) else 0) & 0x04 else 0),
        },
    }


def frame_event(f: int, scancodes: list[int], desc: str) -> dict:
    """Key change in effect for displayed frame f (f-th get_controls at 2307).

    Frame 0 is delivered at the game_body entry 1010:1FD9; frame f >= 1 at the
    f-th (0-based) execution of 1010:2304 switch_pages in the session, which
    immediately precedes that frame's get_controls call at 1010:2307.
    """
    if f == 0:
        point = {"point": "1FD9", "occurrence": 0}
    else:
        point = {"point": "2304", "occurrence": f}
    return {**point, "delay_ms": 0, "scancodes": scancodes,
            "desc": f"frame {f}: {desc}", "frame": f}


def slalom_events() -> list[dict]:
    ev = [frame_event(0, [0x48, 0x4B], "Up down (held), Left down")]
    for f in range(24, FRAME_SCRIPT_LIMIT, 24):
        if (f // 24) % 2 == 1:
            ev.append(frame_event(f, [0xCB, 0x4D], "Left up, Right down"))
        else:
            ev.append(frame_event(f, [0xCD, 0x4B], "Right up, Left down"))
    return ev


def jump_events() -> list[dict]:
    ev = [frame_event(0, [0x48], "Up down (held)")]
    for f in range(1, FRAME_SCRIPT_LIMIT):
        if f % 72 == 8:
            ev.append(frame_event(f, [0x39], "Space down (jump)"))
        elif f % 72 == 9:
            ev.append(frame_event(f, [0xB9], "Space up"))
    return ev


SCENARIOS = {
    "road01_slalom": {
        "description": (
            "Road 1 via menu; Up held from frame 0; Left (0x4B) held for "
            "frames with (f//24)%2==0, Right (0x4D) for (f//24)%2==1, one at "
            "a time, switched at f=24,48,... (break old + make new in one "
            "delivery). Traced until the first game_body return."
        ),
        "events": MENU_TO_ROAD1 + slalom_events(),
        "max_ms": 140000,
        "intended": lambda f: {"in_steer": -1 if (f // 24) % 2 == 0 else 1,
                               "in_jump": 0, "in_throttle": 1},
    },
    "road01_jump": {
        "description": (
            "Road 1 via menu; Up held from frame 0; Space (0x39, Scancode[9] "
            "in the target's key table) make at f%72==8, break at f%72==9. "
            "Traced until the first game_body return."
        ),
        "events": MENU_TO_ROAD1 + jump_events(),
        "max_ms": 140000,
        "intended": lambda f: {"in_steer": 0,
                               "in_jump": 1 if f % 72 == 8 else 0,
                               "in_throttle": 1},
    },
    "road01_cruise": {
        "description": (
            "Skip intro, main menu Start, level select default cursor "
            "(playable level 0 = road 1), then hold Up from game_body "
            "entry; no steering, no jump. Trace the first game_body "
            "session (until crash -> game_body return)."
        ),
        "events": [
            {"time_ms": 8000, "scancodes": [0x1C], "desc": "Enter down (skip intro)"},
            {"time_ms": 8150, "scancodes": [0x9C], "desc": "Enter up"},
            {"time_ms": 12000, "scancodes": [0x1C], "desc": "Enter down (main menu: Start!)"},
            {"time_ms": 12150, "scancodes": [0x9C], "desc": "Enter up"},
            {"time_ms": 16000, "scancodes": [0x1C], "desc": "Enter down (level select: default road)"},
            {"time_ms": 16150, "scancodes": [0x9C], "desc": "Enter up"},
            {"point": "1FD9", "occurrence": 0, "delay_ms": 0, "scancodes": [0x48],
             "desc": "Up down at first game_body entry (1010:1FD9), held to end"},
        ],
        "max_ms": 32000,
    },
    "road01_idle": {
        "description": (
            "Road 1 via menu; no gameplay input at all: the ship stands at the "
            "start until the oxygen runs out (crash 5). Traced until the first "
            "game_body return."
        ),
        "events": MENU_TO_ROAD1,
        "max_ms": 250000,
        "intended": lambda f: {"in_steer": 0, "in_jump": 0, "in_throttle": 0},
    },
    "demo_road00": {
        "description": (
            "No input at all: the intro runs out and the attract demo "
            "(DEMO.REC on ROADS.LZS archive 0) plays. Trace the first "
            "game_body session."
        ),
        "events": [],
        "max_ms": 95000,
    },
}


FIXTURES = ROOT / "tests" / "expected" / "oracle"
FIXTURE_FIELDS = ["x", "y", "z", "vx", "fuel", "oxygen", "steering_angle",
                  "vertical_velocity", "crash", "burning_time", "clock", "on_ground"]


def write_fixture(name: str, forged: Path) -> None:
    """Compact SKYROADS_ORACLE_TRACE_V1 fixture from the full trace."""
    header = {
        "format": "SKYROADS_ORACLE_TRACE_V1",
        "scenario": name,
        "source": "PortForge real-mode interpreter running SKYROADS.EXE sha256 "
                  + sha256(forged / "assets" / "SKYROADS.EXE")
                  + "; produced by tools/oracle_trace.py; see docs/accuracy/oracle.md",
        "sampling": "after tick n at 1010:2AF9 (1010:241B on road-end exit); "
                    "tick 0 = first 1010:2324 after 1010:1FD9",
        "fields": FIXTURE_FIELDS,
    }
    raws = [json.loads(raw) for raw in (OUT / f"{name}.oracle.jsonl").read_text().splitlines()]
    if raws and "sound_fx_time" in raws[0]:
        header["fields"] = FIXTURE_FIELDS + ["sound_fx_time"]
    lines = [json.dumps(header)]
    for r in raws:
        row = {"tick": r["tick"], "frame": r["frame"], **{k: r[k] for k in FIXTURE_FIELDS}}
        if "sound_fx_time" in r:
            row["sound_fx_time"] = r["sound_fx_time"]
        lines.append(json.dumps(row, separators=(",", ":")))
    FIXTURES.mkdir(parents=True, exist_ok=True)
    (FIXTURES / f"{name}.oracle.jsonl").write_text("\n".join(lines) + "\n", newline="\n")
    sc = SCENARIOS[name]
    if "script" in sc:
        shutil.copyfile(sc["script"], FIXTURES / f"{name}.input.txt")
    print(f"wrote fixture {FIXTURES / (name + '.oracle.jsonl')}")


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(forged: Path, rebuild: bool) -> list[str]:
    cmd = [
        "g++", "-std=c++17", "-O2", "-Wall", "-Wextra",
        "-I", str(forged / "port_forge"), "-I", str(forged / "native"),
        str(HARNESS_SRC), "-o", str(HARNESS_EXE),
    ]
    if rebuild or not HARNESS_EXE.exists() or (
            HARNESS_EXE.stat().st_mtime < HARNESS_SRC.stat().st_mtime):
        print("$", " ".join(cmd), flush=True)
        subprocess.run(cmd, check=True)
    return cmd


def run(name: str, forged: Path, build_cmd: list[str], frames: bool = False,
        no_sb: bool = False) -> None:
    sc = SCENARIOS[name]
    assets = WORK / "assets"
    if not assets.exists():
        shutil.copytree(forged / "assets", assets)
    script = WORK / f"{name}.input.json"
    script.write_text(json.dumps({"events": sc["events"]}, indent=1))
    stop_args = ["--stop-after-sessions", "1"]
    if no_sb:
        stop_args.append("--no-sb")
    if frames:
        frames_dir = OUT / f"{name}.frames"
        shutil.rmtree(frames_dir, ignore_errors=True)
        frames_dir.mkdir(parents=True)
        stop_args += ["--frames", str(frames_dir)]
    raw = WORK / f"{name}.raw.jsonl"
    snapshot = forged / "artifacts" / "boot_image_unpoisoned.pfsnapshot"
    cmd = [
        str(HARNESS_EXE), str(snapshot), str(assets), str(forged / "game.json"),
        str(script), str(raw), "--max-ms", str(sc["max_ms"]), *stop_args,
    ]
    print("$", " ".join(cmd), flush=True)
    proc = subprocess.run(cmd, capture_output=True, text=True)
    (WORK / f"{name}.stderr.txt").write_text(proc.stderr)
    print(proc.stderr[-2000:])
    if proc.returncode not in (0,):
        raise SystemExit(f"harness failed rc={proc.returncode}")

    records = [json.loads(line) for line in raw.read_text().splitlines()]
    ticks = [r for r in records if r["type"] == "tick" and r["session"] == 1]
    road = next((r for r in records if r["type"] == "road" and r["session"] == 1), None)
    ret = next((r for r in records if r["type"] == "game_body_return" and r["session"] == 1), None)
    enter = next((r for r in records if r["type"] == "game_body_enter" and r["session"] == 1), None)
    inputs = [r for r in records if r["type"] == "input"]
    if not ticks:
        raise SystemExit("no gameplay ticks reached")
    if "road" in sc and (road is None or sc["road"] not in road["road_archive_matches"]):
        raise SystemExit(f"session 1 is not road {sc['road']}: {road}")
    first_ns = enter["t_ns"] if enter else ticks[0]["t_ns"]
    trace = OUT / f"{name}.oracle.jsonl"
    with trace.open("w", newline="\n") as fh:
        for r in ticks:
            out = {"tick": r["tick"], "frame": r["frame"]}
            for k in ("x", "y", "z", "vx", "fuel", "oxygen", "steering_angle",
                      "vertical_velocity", "sink_velocity",
                      "vertical_acceleration", "crash", "crash_time",
                      "burning_time", "clock", "computed_time", "on_ground",
                      "jumping", "in_throttle", "in_steer", "in_jump"):
                out[k] = r[k]
            for k in ("sound_fx_time", "speaker_word", "sbport", "silence"):
                if k in r:
                    out[k] = r[k]
            out["exit"] = r["exit"]
            out["t_ms"] = round((r["t_ns"] - first_ns) / 1e6, 3)
            out["irq0"] = r["irq0"]
            out["pre"] = r["pre"]
            fh.write(json.dumps(out, separators=(",", ":")) + "\n")
    first_crash = next((r["tick"] for r in ticks if r["crash"] != 0), None)
    meta = {
        "scenario": name,
        "description": sc["description"],
        "program": {"file": "SKYROADS.EXE", "sha256": sha256(forged / "assets" / "SKYROADS.EXE")},
        "boot_snapshot": str(snapshot),
        "runtime": "PortForge real-mode Interpreter + DosServices + Sound Blaster "
                   "interactive-compatibility projection from game.json "
                   "(same world setup as skyroads_forged tools/oracle_binding.hpp "
                   "configure_rm_world); NOT ArtifactV2/ReplaySession",
        "build_command": build_cmd,
        "run_command": cmd,
        "input_timeline": sc["events"],
        "input_delivered": inputs,
        "road": road,
        "game_body_enter": enter,
        "game_body_return": ret,
        "ticks": len(ticks),
        "first_crash_tick": first_crash,
        "sampling": {
            "tick_n": "n-th execution of 1010:2324 (fixed-tick entry) after the "
                      "first game_body entry 1010:1FD9; tick 0 is the first physics tick",
            "top_level_fields": "state AFTER physics tick n, sampled when 1010:2AF9 "
                                "(normal continuation, computed_time++) is about to "
                                "execute, or 1010:241B (road-end call) on early exit",
            "pre": "state BEFORE physics tick n, sampled when 1010:2324 is about to execute",
            "frame": "number of 1010:2304 (switch_pages) executions in this game_body "
                     "minus 1; frame 0 = first displayed frame",
            "clock": "DS:1600 Time (36 Hz) at sample; computed_time = [BP-2]",
            "t_ms": "guest machine time since game_body entry",
        },
        "guest_addresses": {
            "x": "DS:9618 u32 (16.16)", "y": "DS:AF1C u16", "z": "DS:AF2C u16",
            "vx": "DS:54AC s32", "fuel": "DS:5494 u16", "oxygen": "DS:B13C u16",
            "steering_angle": "DS:4568 s16", "vertical_velocity": "DS:9336 s16",
            "sink_velocity": "DS:5496 s16", "vertical_acceleration": "DS:54AA s16",
            "crash": "DS:456E u16", "crash_time": "DS:4558", "burning_time": "DS:456A",
            "clock": "DS:1600", "computed_time": "SS:[BP-2]", "jumping": "SS:[BP-8]",
            "on_ground": "SS:[BP-12]", "in_throttle": "DS:9330 s16",
            "in_steer": "DS:95F4 s16", "in_jump": "DS:547A",
            "source": "skyroads_forged tools/gameplay_tick_oracle.cpp, "
                      "tools/port_snapshot_bridge.cpp",
        },
    }
    if "intended" in sc:
        mism = []
        for r in ticks:
            want = sc["intended"](r["frame"])
            got = {k: r[k] for k in want}
            if got != want:
                mism.append({"tick": r["tick"], "frame": r["frame"],
                             "want": want, "got": got})
        meta["input_check"] = {
            "rule": "in_* fields (sampled after tick n) equal the intended "
                    "per-frame key state of frame f",
            "ticks_checked": len(ticks), "mismatches": len(mism),
            "first_mismatches": mism[:20],
        }
        print(f"input check: {len(mism)} mismatches of {len(ticks)}")
    meta["input_timeline_note"] = (
        "Events with a 'point' are delivered at the first instruction "
        "boundary after that code address executes for the given 0-based "
        "occurrence (frame f>=1: 2304 occurrence f; frame 0: 1FD9).")
    (OUT / f"{name}.meta.json").write_text(json.dumps(meta, indent=1))
    print(f"wrote {trace} ({len(ticks)} ticks, first crash tick {first_crash})")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("scenario", nargs="?", default="road01_cruise",
                    choices=[*SCENARIOS, "all", "road01_steer_jump"])
    ap.add_argument("--script", type=Path, help="frame-indexed SKYROADS_INPUT_V1 script")
    ap.add_argument("--road", type=int, default=1, help="road 1..30 for --script")
    ap.add_argument("--name", help="scenario name for --script outputs")
    ap.add_argument("--no-sb", action="store_true",
                    help="no Sound Blaster: the original takes its PC-speaker path")
    ap.add_argument("--suffix", default="", help="appended to the scenario's output names")
    ap.add_argument("--fixture", action="store_true",
                    help="also write the compact fixture to tests/expected/oracle/")
    ap.add_argument("--fixture-only", action="store_true",
                    help="write the fixture from an existing trace without running")
    ap.add_argument("--forged", type=Path, default=os.environ.get("SKYROADS_FORGED"),
                    required="SKYROADS_FORGED" not in os.environ,
                    help="the PortForge checkout that runs the original SKYROADS.EXE "
                         "(or the SKYROADS_FORGED environment variable)")
    ap.add_argument("--rebuild", action="store_true")
    ap.add_argument("--frames", action="store_true",
                    help="also dump every displayed gameplay frame")
    args = ap.parse_args()
    WORK.mkdir(parents=True, exist_ok=True)
    HARNESS_EXE.parent.mkdir(parents=True, exist_ok=True)
    build_cmd = build(args.forged, args.rebuild)
    if args.script:
        name = args.name or args.script.name.split(".")[0]
        SCENARIOS[name] = script_scenario(args.script, args.road)
        if not args.fixture_only:
            run(name, args.forged, build_cmd, args.frames, args.no_sb)
        if args.fixture or args.fixture_only:
            write_fixture(name, args.forged)
        return 0
    names = (list(SCENARIOS) if args.scenario == "all" else
             ["road01_slalom", "road01_jump"]
             if args.scenario == "road01_steer_jump" else [args.scenario])
    if args.suffix:
        for name in names:
            SCENARIOS[name + args.suffix] = SCENARIOS[name]
        names = [name + args.suffix for name in names]
    for name in names:
        if not args.fixture_only:
            run(name, args.forged, build_cmd, args.frames, args.no_sb)
        if args.fixture or args.fixture_only:
            write_fixture(name, args.forged)
    return 0


if __name__ == "__main__":
    sys.exit(main())
