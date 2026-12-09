"""Compare selected fighter inputs at externally selected CE speeds."""
import argparse
import json
import re
import sys
import time
from pathlib import Path

import psutil
import win32process

from agent import Game
from close_reset import recall
from memory import Practice, DISPLAY
from mod_console import Console
from fa_sweep import actor_root, character_args, run_data, sequence, KEYS


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    character_args(ap)
    ap.add_argument("label", choices=["normal","accelerated"])
    ap.add_argument("--moves", nargs="+", required=True)
    args = ap.parse_args()
    char_id, profile, moves = run_data(args)
    folder, label = args.folder, args.label
    valid = {m["command"] for m in moves}
    probes = []
    for cmd in args.moves:
        dash = cmd.endswith("~F") and cmd not in valid
        notation = cmd[:-2] if dash else cmd
        if notation not in valid:
            ap.error(f"Not in selected catalog: {notation}")
        steps = sequence(notation,profile) + ([("f",48)] if dash else [])
        probes.append((cmd,[("".join(KEYS[c] for c in chord.split("+") if c),n) for chord,n in steps]))
    game = Game()
    if game.backend != "foreground":
        ap.error("This probe samples individual keyboard transitions; use foreground input")
    p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(game.window)[1]), True)
    log = Console(p.handle)
    folder.mkdir(parents=True, exist_ok=True)
    original = p.state()
    try:
        actor_root(p,char_id)
        for rep in range(2):
            for name, keys in probes:
                for mode in ("hit","block"):
                    recall(game,p)
                    time.sleep(.85)  # discard pre-recall frames from all 32 rollback slots
                    p.set("block" if mode=="block" else "stand","off")
                    base=actor_root(p,char_id)
                    display=p.pointer(DISPLAY)+0x44
                    baseline=log.tail()[-1]
                    def frame():
                        return max(p.unpack(base+i*0x1c440+0x1824) for i in range(32))
                    held=set()
                    start=time.perf_counter()
                    initial=frame()
                    history=[]
                    try:
                        for chord,length in keys+[("",130)]:
                            game.check()
                            for k in held-set(chord):
                                game.input.keyUp(k)
                            for k in set(chord)-held:
                                game.input.keyDown(k)
                            held=set(chord)
                            target=frame()+length
                            while frame()<target:
                                value=p.unpack(display)
                                if not history or value!=history[-1]:
                                    history.append(value)
                                if time.perf_counter()-start>8:
                                    raise RuntimeError("Game frame counter stalled")
                                time.sleep(.001)
                    finally:
                        for k in held:
                            game.input.keyUp(k)
                    fps=round((frame()-initial)/(time.perf_counter()-start),1)
                    lines=log.tail()
                    events=lines[len(lines)-lines[::-1].index(baseline):]
                    numbers=[m[1] for l in events if (m:=re.search(r" fa:(\S+)$",l))]
                    values=[v for v in history if v!=1000]
                    row=dict(command=name,mode=mode,rep=rep+1,speed=label,fps=fps,
                             hud=values[-1:] or None,mod=numbers[-1:] or None,trace=history,events=events)
                    with (folder/f"{label}.jsonl").open("a",encoding="utf8") as f:
                        f.write(json.dumps(row)+"\n")
                    print(name,mode,fps,row["mod"],row["hud"],flush=True)
    finally:
        from memory import DUMMY
        p.set(next((k for k,v in DUMMY.items() if v==original["dummy"]),None),
              {0:"off",1:"on"}.get(original["counter"]))
        p.handle.Close()


if __name__=="__main__":
    main()
