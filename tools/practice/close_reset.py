"""Use Practice's remembered state as a point-blank restart."""
import argparse
import json
import time

import psutil
import win32process

from agent import Game
from memory import Practice, HEAT


def recall(game, practice):
    game.play([("c", 3), ("", 25)], {})
    distance = practice.distance()
    if not 0 < distance < 1.5:
        raise RuntimeError(f"Close restart not loaded (distance {distance:.2f}); prepare again")
    return distance


def prepare(game, practice):
    # Full restart once so the saved state contains fresh resources for the
    # selected Heat mode. C subsequently restores both position and resources.
    for actor in ("player_direction","opponent_direction"):
        if practice.fields()[actor]!=0:
            practice.write_field(actor,0)
    game.play([("v+j", 3), ("", 80)], {})
    side = practice.unpack(practice.pointer((0x9bdc7d8,)) + 4)
    if side not in (0, 1):
        raise RuntimeError("Unknown player side")
    forward, back = ("d", "a") if side else ("a", "d")
    game.play([(forward, 45), ("", 8)], {})
    if not 0 < practice.distance() < 1.5:
        raise RuntimeError("Could not reach point-blank distance")
    game.save_state()
    # Prove a recall took place (not merely that we were already close).
    game.play([(back, 75), ("", 8)], {})
    if not practice.distance() > 1.6:
        raise RuntimeError("Could not verify the saved state's recall")
    return recall(game, practice)


def prepare_rear(game, p, who):
    settings = p.fields()
    changes = dict(mode=0, position=1, swap=0, camera=0, apply_record=1,
                   player_direction=3 if who=="player" else 0,
                   opponent_direction=3 if who=="opponent" else 0,
                   player_posture=0, opponent_posture=0, dummy=2 if who=="player" else 0)
    try:
        for key,value in changes.items():
            p.write_field(key,value)
        game.play([("v+j",3),("",85)],{})
        if who=="opponent":
            side = p.unpack(p.pointer((0x9bdc7d8,))+4)
            if side not in (0,1):
                raise RuntimeError("Unknown player side")
            game.play([("d" if side else "a",45),("",8)],{})
        else:
            # Keep the back-turned fighter neutral while the dummy closes in.
            deadline=time.monotonic()+35
            while p.distance()>=1.35 and time.monotonic()<deadline:
                game.check()
                time.sleep(.05)
        if not 0<p.distance()<1.5:
            raise RuntimeError(f"Could not establish close {who}-back setup: {p.distance():.2f}")
        p.write_field("dummy",0)
        game.save_state()
        game.play([("v+j",3),("",85)],{})
        if p.distance()<1.6:
            raise RuntimeError("Cannot distinguish full restart from close recall")
        return recall(game,p)
    except BaseException:
        for key in changes:
            p.write_field(key,settings[key])
        raise


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("action", choices=["prepare", "reset"])
    ap.add_argument("--heat", choices=HEAT, help="Heat mode to store in the new state")
    ap.add_argument("--back-turned",choices=("player","opponent"),help="Save the named fighter facing away")
    args = ap.parse_args()
    if (args.heat or args.back_turned) and args.action != "prepare":
        ap.error("Changing Heat requires a new saved state; use prepare")
    g = Game()
    p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(g.window)[1]), args.action=="prepare")
    try:
        if args.heat:
            p.set(heat=args.heat)
        distance = (prepare_rear(g,p,args.back_turned) if args.back_turned else
                    (prepare if args.action == "prepare" else recall)(g, p))
        print(json.dumps(dict(distance=distance, **p.state())))
    finally:
        p.handle.Close()
