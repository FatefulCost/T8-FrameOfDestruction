"""Exercise the selected fighter's Heat Engagers with empty, active or dashed Heat."""
import argparse
import json
import threading
import time
from pathlib import Path

import psutil
import win32process

from agent import Game
from fa_sweep import KEYS, actor_root, character_args, run_data, sequence
from memory import DISPLAY, Practice, SETTINGS, HEAT
from close_reset import prepare, recall
from mod_console import Console


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    character_args(ap)
    ap.add_argument("heat", choices=["empty", "active", "dash"])
    ap.add_argument("--moves", nargs="+", help="Override catalog Heat Engager discovery")
    args = ap.parse_args()
    char_id, profile, catalog = run_data(args)
    moves = args.moves or [m["command"] for m in catalog if "heat engager" in (m.get("notes") or "").lower()]
    if not moves:
        ap.error("No Heat Engagers tagged in this catalog; specify --moves")
    g = Game()
    p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(g.window)[1]), True)
    log = Console(p.handle)
    cfg = p.pointer(SETTINGS)
    saved = p.state()
    args.folder.mkdir(parents=True, exist_ok=True)
    try:
        actor_root(p,char_id)
        p.set(heat="empty" if args.heat == "empty" else "active")
        prepare(g,p)
        for index,cmd in enumerate(moves):
            try:
                inputs = sequence(cmd,profile)
            except ValueError as exc:
                with (args.folder/"heat.jsonl").open("a",encoding="utf8") as f:
                    f.write(json.dumps(dict(cmd=cmd,heat=args.heat,status="needs_setup",reason=str(exc)))+"\n")
                continue
            for mode in ("hit","block","counter"):
                recall(g,p)
                root = actor_root(p,char_id)
                p.set("block" if mode=="block" else "stand","on" if mode=="counter" else "off")
                tag = f"{args.heat}-{index+1:03}-{mode}"
                def shot(label):
                    image = g.screenshot()
                    image.thumbnail((1200,675))
                    image.save(args.folder / f"{tag}-{label}.jpg", quality=90)
                shot("before")
                tail = log.tail()[-1]
                hud = p.pointer(DISPLAY)+0x44
                trace = []
                stop = threading.Event()
                errors = []
                start = time.monotonic()
                def observe():
                    try:
                        while not stop.is_set():
                            _,a=max((p.unpack(root+i*0x1c440+0x1824),root+i*0x1c440) for i in range(32))
                            state=(p.unpack(a+0xe220+0x550),p.unpack(a+0x634),p.unpack(hud))
                            if not trace or tuple(trace[-1][1:]) != state:
                                trace.append([round((time.monotonic()-start)*1000),*state])
                            stop.wait(.007)
                    except Exception as e:
                        errors.append(str(e))
                worker=threading.Thread(target=observe)
                worker.start()
                try:
                    steps=inputs.copy()
                    if args.heat=="dash":
                        steps += [("f",48)]
                    g.play(steps,KEYS)
                    time.sleep(.4)
                    shot("impact")
                    time.sleep(.8)
                    shot("late")
                    time.sleep(.8)
                finally:
                    stop.set()
                    worker.join()
                if errors:
                    raise RuntimeError(str(errors))
                lines=log.tail()
                events=lines[len(lines)-lines[::-1].index(tail):]
                nums=[v[3] for v in trace if v[3]!=1000]
                rec=dict(cmd=cmd,mode=mode,heat=args.heat,trace=trace,events=events,evidence=tag)
                with (args.folder/"heat.jsonl").open("a",encoding="utf8") as f:
                    f.write(json.dumps(rec)+"\n")
                print(tag, nums[-1:], events[-2:],flush=True)
    finally:
        if p.pointer(SETTINGS)==cfg:
            p.set(heat=next(k for k,v in HEAT.items() if v==saved["heat"]))
            for off,k in [(4,"dummy"),(0x40,"counter")]:
                win32process.WriteProcessMemory(p.handle,cfg+off,saved[k].to_bytes(4,"little"))
        p.handle.Close()


if __name__=="__main__":
    main()
