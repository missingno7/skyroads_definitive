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

--frames also writes every displayed gameplay frame of the traced session to
artifacts/oracle/<scenario>.frames/ (see `skyroads-verify frames`).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "artifacts" / "oracle"
# Committed source (not part of the CMake build: it needs the PortForge headers).
HARNESS_SRC = ROOT / "tools" / "oracle" / "verify_oracle_harness.cpp"
HARNESS_EXE = OUT / "harness" / "oracle_trace_harness.exe"
WORK = OUT / "work"
DEFAULT_FORGED = Path(r"D:\Games\DOS\dos_recosystem\skyroads_forged")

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


def run(name: str, forged: Path, build_cmd: list[str], frames: bool = False) -> None:
    sc = SCENARIOS[name]
    assets = WORK / "assets"
    if not assets.exists():
        shutil.copytree(forged / "assets", assets)
    script = WORK / f"{name}.input.json"
    script.write_text(json.dumps({"events": sc["events"]}, indent=1))
    stop_args = ["--stop-after-sessions", "1"]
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
    ap.add_argument("--forged", type=Path, default=DEFAULT_FORGED)
    ap.add_argument("--rebuild", action="store_true")
    ap.add_argument("--frames", action="store_true",
                    help="also dump every displayed gameplay frame")
    args = ap.parse_args()
    WORK.mkdir(parents=True, exist_ok=True)
    HARNESS_EXE.parent.mkdir(parents=True, exist_ok=True)
    build_cmd = build(args.forged, args.rebuild)
    names = (list(SCENARIOS) if args.scenario == "all" else
             ["road01_slalom", "road01_jump"]
             if args.scenario == "road01_steer_jump" else [args.scenario])
    for name in names:
        run(name, args.forged, build_cmd, args.frames)
    return 0


if __name__ == "__main__":
    sys.exit(main())
