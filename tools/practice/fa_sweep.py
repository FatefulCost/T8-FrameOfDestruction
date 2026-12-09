"""Live 3.03.02 Practice sweep: TekkenDocs inputs vs overlay console and game HUD."""
import argparse
import json
import re
import threading
import time
import urllib.request
from pathlib import Path

import psutil
import win32process

from agent import Game
from memory import Practice, DISPLAY
from mod_console import Console
from close_reset import prepare, recall


from characters import ROSTER
KEYS = dict(f="a", b="d", d="s", u="w", **dict(zip("1234", "uijk")))
SPECIAL = {
    "R.": "requires Rage", "(During": "requires enemy wall stun", "BT.": "requires back turn",
    "FDFA.": "requires face-down wakeup", "FDFT.": "requires face-down wakeup",
    "OTG.": "requires grounded opponent", "Tackle.": "requires mounted opponent",
    "Back throw": "rear angle", "Left throw": "left flank", "Right throw": "right flank",
}


def catalog(url):
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=30) as f:
        page = f.read().decode()
    pool = json.loads(json.loads(re.search(r"streamController.enqueue\((.*?)\);", page)[1]))
    def obj(value):
        return {pool[int(k[1:])]: pool[v] if v >= 0 else None for k, v in value.items()}
    moves = next(obj(rec)["moves"] for rec in pool if isinstance(rec, dict)
                 and "moves" in obj(rec) and isinstance(obj(rec)["moves"], list))
    return [{k: v for k, v in obj(pool[i]).items()
             if k in ("command", "name", "startup", "hitLevel", "hit", "block", "counterHit", "damage", "notes")}
            for i in moves]


def sequence(command, profile=None):
    profile = profile or {}
    if command in profile.get("recipes", {}):
        return [tuple(step) for step in profile["recipes"][command]]
    pre = []
    for prefix, reason in SPECIAL.items():
        if command.startswith(prefix):
            raise ValueError(reason)
    if command.startswith("H."):
        pre += [("2+3", 3), ("", 100)]
        command = command[2:]
    if command.startswith("FC."):
        pre += [("d", 24)]
        command = command[3:]
    if command.startswith("ws"):
        pre += [("d", 24), ("", 2)]
        command = command[2:]
    if command.startswith("SS."):
        pre += [("u", 3), ("", 7)]
        command = command[3:]
    for stance, steps in profile.get("stances", {}).items():
        if command == stance or command.startswith(stance + "."):
            pre.extend(steps)
            command = command[len(stance):].lstrip(".")
            break
    if command.startswith("WR."):
        pre += [("f", 2), ("", 2), ("f", 2), ("", 2), ("f", 32)]
        command = command[3:]
    if command.startswith("qcb"):
        pre += [("d", 2), ("d+b", 2)]
        command = "b" + command[3:]
    steps = pre[:]
    for part in re.split(r"([,:~])", command.lower()):
        if not part:
            continue
        if part in (",", "~", ":"):
            steps.append(("", 6 if part == "," else 1))
        elif part == "n":
            steps.append(("", 2))
        elif re.fullmatch(r"[fbdu1-4+]+", part):
            chord = "+".join(c for c in part if c != "+")
            steps.append((chord, 3))
        else:
            raise ValueError("untranslated input: " + part)
    return steps


def actor_root(p, char_id):
    root = p.pointer((0x959a320, 0x10, 0x68, 8, 0x88))
    if p.unpack(p.pointer((0x9bdc7d8,)) + 4) != 0 or p.unpack(root + 0xe220 + 0x168) != char_id:
        raise RuntimeError(f"Expected right-side local character ID {char_id}")
    return root


def trial(g, p, log, move, mode, steps, evidence, char_id):
    actor_root(p, char_id)
    # A reset also restores facing, Heat and distance after knockdowns and side switches.
    recall(g,p)
    levels = re.findall(r"[hmlt]", (move["hitLevel"] or "").lower())
    low = bool(levels and levels[-1] == "l")
    p.set(("crouch-block" if low else "block") if mode == "block" else "stand",
          "on" if mode == "counter" else "off")
    if mode == "whiff":
        g.play([("d", 100), ("", 8)], {})
    hud = p.pointer(DISPLAY) + 0x44
    initial = p.unpack(hud)
    last = log.tail()[-1]
    trace = []
    errors = []
    stop = threading.Event()
    start = time.monotonic()
    def observe():
        try:
            while not stop.is_set():
                v = p.unpack(hud)
                if not trace or trace[-1][1] != v:
                    trace.append((round((time.monotonic()-start)*1000), v))
                stop.wait(.007)
        except Exception as exc:
            errors.append(str(exc))
    sampler = threading.Thread(target=observe)
    sampler.start()
    try:
        g.play(steps, KEYS)
        if evidence:
            for i in range(8):
                time.sleep(.13)
                g.screenshot().save(evidence / f"{i}.png")
        # Allow late stance/publication changes and throws to finish.
        time.sleep(2.1 if "t" in levels or move["command"].startswith("H.") else 1.3)
    finally:
        stop.set()
        sampler.join()
    tail = log.tail()
    if last not in tail or errors:
        raise RuntimeError("Lost trial boundary / HUD reader: " + str(errors))
    events = tail[len(tail)-tail[::-1].index(last):]
    relevant = [e for e in events if re.search(rf"p1:\s+char: [^(]+\({char_id}\) move_id:", e) or
                re.search(r"p1:\s+move_id:.*(?:published|late stance) fa:", e)]
    hud_values = [v for _, v in trace if v != 1000]
    actual = hud_values[-1] if hud_values else None
    match = re.search(r" fa:([+-]?\d+)$", relevant[-1]) if relevant else None
    mod = int(match[1]) if match else None
    status = ("unresolved" if initial != 1000 or mod is None or actual is None else
              "mismatch_candidate" if mod != actual else "same_number")
    return dict(command=move["command"], mode=mode, status=status, mod=mod,
                hud=actual, hud_trace=trace, initial_hud=initial, events=events)


def character_args(ap):
    ap.add_argument("folder", type=Path)
    ap.add_argument("--character", choices=ROSTER, required=True)
    ap.add_argument("--docs-slug", help="Override the TekkenDocs character URL slug")
    ap.add_argument("--profile", type=Path, help="Override the selected fighter's optional scenario profile")
    ap.add_argument("--recipes", type=Path, help='JSON map of notation to verified [[chord, frames], ...] steps')


def run_data(args):
    folder = args.folder
    folder.mkdir(parents=True, exist_ok=True)
    src = folder / "catalog.json"
    slug = args.docs_slug or args.character
    if not re.fullmatch(r"[a-z0-9_-]+", slug):
        raise ValueError("Invalid TekkenDocs slug")
    url = f"https://tekkendocs.com/t8/{slug}"
    meta = folder / "run.json"
    identity = dict(character=args.character, char_id=ROSTER[args.character][2], source=url,
                    profile="3.03.02", player_side="right")
    if meta.exists() and json.loads(meta.read_text(encoding="utf8")) != identity:
        raise ValueError("Run folder belongs to a different character, source or build")
    if (src.exists() or (folder/"results.jsonl").exists()) and not meta.exists():
        raise ValueError("Unidentified legacy run; use a new folder")
    path = args.profile or Path(__file__).with_name("profiles") / (args.character + ".json")
    profile = json.loads(path.read_text(encoding="utf8")) if args.profile or path.exists() else {}
    if profile and profile.get("character") != args.character:
        raise ValueError("Scenario profile does not match --character")
    if args.recipes:
        profile.setdefault("recipes", {}).update(json.loads(args.recipes.read_text(encoding="utf8")))
    moves = json.loads(src.read_text(encoding="utf8")) if src.exists() else catalog(url)
    meta.write_text(json.dumps(identity, indent=2), encoding="utf8")
    src.write_text(json.dumps(moves, ensure_ascii=False, indent=2), encoding="utf8")
    return identity["char_id"], profile, moves


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    character_args(ap)
    ap.add_argument("--commands", nargs="*")
    ap.add_argument("--modes", nargs="+", default=["hit", "block", "counter"],
                    choices=["hit", "block", "counter", "whiff"])
    ap.add_argument("--evidence", action="store_true")
    args = ap.parse_args()
    folder = args.folder
    char_id, profile, moves = run_data(args)
    out = folder / "results.jsonl"
    done = {(r["command"], r["mode"]) for row in (out.read_text().splitlines() if out.exists() else [])
            if (r := json.loads(row))}
    g = Game()
    p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(g.window)[1]), True)
    log = Console(p.handle)
    prior = p.state()
    try:
        actor_root(p,char_id)
        prepare(g,p)
        for i, move in enumerate(moves):
            cmd = move["command"]
            if args.commands and cmd not in args.commands:
                continue
            for mode in args.modes:
                if (cmd, mode) in done:
                    continue
                try:
                    steps = sequence(cmd, profile)
                except ValueError as exc:
                    record = dict(command=cmd, mode=mode, status="needs_setup", reason=str(exc))
                else:
                    evidence = folder / f"{i+1:03}-{mode}" if args.evidence else None
                    if evidence:
                        evidence.mkdir(exist_ok=True)
                    record = trial(g, p, log, move, mode, steps, evidence, char_id)
                with out.open("a", encoding="utf8") as f:
                    f.write(json.dumps(record) + "\n")
            print(f"{i+1}/{len(moves)} {cmd}", flush=True)
    finally:
        try:
            p.set(next((k for k, n in {"stand":0,"block":1,"crouch":3,"crouch-block":4}.items()
                        if n == prior["dummy"]), None), {0:"off",1:"on"}.get(prior["counter"]))
        finally:
            p.handle.Close()


if __name__ == "__main__":
    main()
