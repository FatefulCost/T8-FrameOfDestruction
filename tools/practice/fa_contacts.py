"""Compare throws with and without auto-escape, and exercise last-hit CH setups."""
import argparse
import json
import re
import sys
import threading
import time
from pathlib import Path

import psutil
import win32process

from agent import Game
from fa_sweep import KEYS, actor_root, character_args, run_data, sequence
from memory import Practice, SETTINGS, DISPLAY
from mod_console import Console
from close_reset import prepare, recall


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    character_args(ap)
    ap.add_argument("--moves", nargs="+", help="Throw commands (default: throws in the selected catalog)")
    ap.add_argument("--settle-seconds", type=float, default=2.6,
                    help="Observation time after the last input; increase for long throw animations")
    ap.add_argument("--last-hit", metavar="COMMAND", help="Test final CH at multiple start distances instead of throws")
    ap.add_argument("--spacing", type=int, nargs="+", help="Back-walk frames for last-hit cases")
    args = ap.parse_args()
    char_id, profile, catalog = run_data(args)
    folder = args.folder
    by_command = {m["command"]: m for m in catalog}
    commands = ([args.last_hit] if args.last_hit else args.moves or
                [c for c,m in by_command.items() if "t" in (m.get("hitLevel") or "").lower()])
    if not commands or any(c not in by_command for c in commands):
        ap.error("Select command(s) present in this character's catalog")
    folder.mkdir(exist_ok=True, parents=True)
    g = Game()
    p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(g.window)[1]), True)
    log = Console(p.handle)
    cfg = p.pointer(SETTINGS)
    saved = [(o, p.unpack(cfg+o, f), f) for o, f in [(4,"<i"), (0x40,"<i"), (0x5d,"<B")]]
    import struct
    def put(off, val, fmt):
        win32process.WriteProcessMemory(p.handle, p.pointer(SETTINGS)+off, struct.pack(fmt, val))

    def run(cmd, posture, escape, third, spacing=None):
        if spacing is None:
            recall(g,p)
        else:
            g.play([("v+j",3),("",70)], {})
        p.set(posture, "off" if spacing is None else "on")
        put(0x5d, escape, "<B")
        base = actor_root(p,char_id)
        if spacing is not None:
            g.play(([("d",spacing)] if spacing else [])+[("",6)], {})
        else:
            g.play([("",12)], {})  # allow the dummy to assume the requested posture
        hud = p.pointer(DISPLAY)+0x44
        last = log.tail()[-1]
        trace = []
        stop = threading.Event()
        errors = []
        switch = []
        def watch():
            try:
                while not stop.is_set():
                    # Most recent rollback frame, not slot zero.
                    _, a = max((p.unpack(base+i*0x1c440+0x1824),base+i*0x1c440) for i in range(32))
                    row = (p.unpack(a+0xe220+0x550),p.unpack(a+0x634),p.unpack(a+0x1608),
                           p.unpack(hud),p.unpack(a+0x550))
                    if not trace or trace[-1] != row:
                        trace.append(row)
                    if third and not switch and row[0] == third["switch_move"] and (
                            row[2] >= third["damage"] if posture == "stand" else row[4] == third["block_reaction"]):
                        p.set("stand","on")
                        switch.append(len(trace))
                    stop.wait(.005)
            except Exception as exc:
                errors.append(str(exc))
        worker = threading.Thread(target=watch)
        worker.start()
        try:
            follow = profile.get("timed_followups", {}).get(cmd)
            if follow:
                g.play(sequence(follow["prefix"], profile),KEYS)
                until=time.monotonic()+1.5
                while time.monotonic()<until:
                    if trace and trace[-1][0]==follow["move_id"]:
                        break
                    time.sleep(.002)
                else:
                    raise ValueError("timed follow-up move did not start")
                steps=follow["steps"]
            else:
                steps=sequence(cmd, profile)
            g.play(steps,KEYS)
            time.sleep(args.settle_seconds)
            slug = re.sub(r"[^a-zA-Z0-9._-]", "_", cmd)
            screenshot = folder / f"{slug}-{posture}-{escape}-{spacing}.png"
            g.screenshot().save(screenshot)
        finally:
            stop.set()
            worker.join()
        if errors:
            raise RuntimeError(str(errors))
        tail=log.tail()
        events=tail[len(tail)-tail[::-1].index(last):]
        rec=dict(cmd=cmd,posture=posture,escape=escape,third=third,switch=switch,spacing=spacing,trace=trace,
                 events=events,screenshot=screenshot.name)
        with (folder/"contacts.jsonl").open("a",encoding="utf8") as f:
            f.write(json.dumps(rec)+"\n")
        nums=[r[3] for r in trace if r[3]!=1000]
        print(cmd,posture,escape,switch,"HUD",nums[-1:] ,"mod",events[-1:],flush=True)

    try:
        actor_root(p,char_id)
        prepare(g,p)
        for cmd in commands:
            try:
                if args.last_hit:
                    case = profile.get("last_hit", {}).get(cmd,{})
                    if "switch_move" in case:
                        for posture in ("block","stand"):
                            run(cmd,posture,0,case)
                    for spacing in args.spacing or case.get("spacing", [40,80,120]):
                        run(cmd,"stand",0,False,spacing)
                else:
                    notes = (by_command[cmd].get("notes") or "").lower()
                    posture = profile.get("postures", {}).get(cmd, "crouch" if "crouch throw" in notes else "stand")
                    for escape in (0,1):
                        run(cmd,posture,escape,False)
            except ValueError as exc:
                with (folder/"contacts.jsonl").open("a",encoding="utf8") as f:
                    f.write(json.dumps(dict(cmd=cmd,status="needs_setup",reason=str(exc)))+"\n")
    finally:
        for off, val, fmt in saved:
            put(off,val,fmt)
        p.handle.Close()


if __name__=="__main__":
    main()
