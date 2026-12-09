"""Screen-based TEKKEN 8 Practice driver. See README.md in this directory."""
import argparse
import json
import os
import re
import sys
import time
from pathlib import Path


def fa(text):
    text = text.strip().replace("−", "-")
    # A missing sign is ambiguous: OCR commonly drops the thin minus glyph.
    return int(text) if re.fullmatch(r"(?:[+-][0-9]{1,3}|0)", text) else None


def verdict(before, observations):
    result = {}
    for key in ("hud", "mod"):
        values = [fa(row[key]) for row in observations]
        # Ignore blanks after a transient label fades, but require two
        # consecutive readings of the last visible value.
        end = next((i for i in reversed(range(len(values))) if values[i] is not None), -1)
        if end < 1 or values[end - 1] != values[end]:
            return {"status": "inconclusive", "reason": f"unstable or missing {key}"}
        result[key] = values[end]
        if fa(before[key]) == result[key] and not any(
                v is not None and v != result[key] for v in values[:end]):
            return {"status": "inconclusive", "reason": f"unchanged {key}"}
    if not any(all(fa(row[k]) == result[k] for k in result) for row in observations):
        return {"status": "inconclusive", "reason": "final values never visible together"}
    delta = result["mod"] - result["hud"]
    return dict(result, delta=delta, status="mismatch" if delta else "match")


def rect(box, size):
    if (len(box) != 4 or not 0 <= box[0] < box[2] <= size[0]
            or not 0 <= box[1] < box[3] <= size[1]):
        raise ValueError(f"Invalid crop {box} for client {size}")
    return tuple(box)


class Game:
    def __init__(self):
        import ctypes
        import win32gui
        import win32process
        import psutil
        import pydirectinput
        from PIL import ImageGrab

        ctypes.windll.user32.SetProcessDPIAware()
        self.gui, self.input, self.grab = win32gui, pydirectinput, ImageGrab.grab
        self.input.PAUSE = 0
        windows = []

        def find(hwnd, _):
            if not win32gui.IsWindowVisible(hwnd) or not win32gui.GetWindowText(hwnd):
                return
            pid = win32process.GetWindowThreadProcessId(hwnd)[1]
            try:
                if psutil.Process(pid).name().lower() == "polaris-win64-shipping.exe":
                    windows.append(hwnd)
            except (psutil.NoSuchProcess, psutil.AccessDenied):
                pass

        win32gui.EnumWindows(find, None)
        if len(windows) != 1:
            raise RuntimeError(f"Expected one visible TEKKEN game window, found {len(windows)}")
        self.window = windows[0]
        self.backend = os.environ.get("T8_PRACTICE_INPUT", "foreground").lower()
        if self.backend in ("window","practice"):
            from window_input import WindowInput
            pid = win32process.GetWindowThreadProcessId(self.window)[1]
            self.input = WindowInput(self.window, pid, pydirectinput.KEYBOARD_MAPPING)
            self.fight = None
            self.check()
            return
        if self.backend != "foreground":
            raise ValueError("T8_PRACTICE_INPUT must be practice, window or foreground")
        try:
            win32gui.SetForegroundWindow(self.window)
        except Exception:
            import win32com.client
            win32com.client.Dispatch("WScript.Shell").SendKeys("%")
            try:
                win32gui.SetForegroundWindow(self.window)
            except Exception:
                pass
        print("Waiting up to 10 seconds for the TEKKEN window to have focus.", file=sys.stderr)
        deadline = time.monotonic() + 10
        while win32gui.GetForegroundWindow() != self.window and time.monotonic() < deadline:
            time.sleep(.1)
        self.check()

    def check(self):
        if self.backend != "foreground":
            self.input.check_target()
            if self.gui.IsIconic(self.window):
                raise RuntimeError("Restore the TEKKEN window; it may remain in the background")
            return
        if self.gui.GetForegroundWindow() != self.window or self.gui.IsIconic(self.window):
            raise RuntimeError("Game lost focus")

    def screenshot(self):
        self.check()
        if self.backend != "foreground":
            from window_input import capture_client
            return capture_client(self.window)
        _, _, w, h = self.gui.GetClientRect(self.window)
        x, y = self.gui.ClientToScreen(self.window, (0, 0))
        return self.grab(bbox=(x, y, x + w, y + h), all_screens=True)

    def save_state(self):
        if self.backend == "practice":
            from fight_input import FightInput
            if self.fight is None:
                self.fight = FightInput(self.window)
            self.check()
            return self.fight.save_state(self.check)
        self.play([("n",3),("",25),("w",3),("",8),("j",3),("",35)],{})

    def play(self, steps, bindings):
        if self.backend == "practice":
            from fight_input import FightInput
            if self.fight is None:
                self.fight = FightInput(self.window)
            return self.fight.play(steps, bindings, self.check)
        held = set()
        try:
            for keys, frames in steps:
                wanted = {bindings.get(k, k) for k in keys.split("+")} if keys else set()
                if not wanted <= self.input.KEYBOARD_MAPPING.keys() or not isinstance(frames, int) or frames < 1:
                    raise ValueError(f"Invalid input step: {keys!r}, {frames}")
                self.check()
                for k in sorted(held - wanted):
                    self.input.keyUp(k)
                    held.remove(k)
                for k in sorted(wanted - held):
                    held.add(k)
                    self.input.keyDown(k)
                time.sleep(frames / 60)
        finally:
            if self.backend == "window":
                for k in held:
                    self.input.keyUp(k)
            else:
                self._release_foreground(held)

    def _release_foreground(self, held):
        # A mouse-corner failsafe must not block cleanup of held keys.
        failsafe = self.input.FAILSAFE
        self.input.FAILSAFE = False
        try:
            for k in held:
                self.input.keyUp(k, _pause=False)
        finally:
            self.input.FAILSAFE = failsafe


def read_pair(image, crops):
    import pytesseract
    from PIL import ImageOps
    result = {}
    for key in ("hud", "mod"):
        region = ImageOps.autocontrast(image.crop(rect(crops[key], image.size)).convert("L"))
        result[key] = pytesseract.image_to_string(
            region.resize((region.width * 3, region.height * 3)),
            config="--psm 7 -c tessedit_char_whitelist=0123456789+-").strip()
    return result


def scan(game, profile, folder, only, config_dir):
    import pytesseract
    from PIL import Image, ImageChops, ImageStat
    pytesseract.get_tesseract_version()
    moves = profile["moves"]
    if only:
        moves = {only: moves[only]}
    folder.mkdir(parents=True, exist_ok=False)
    trial_id = 0
    for mode, setup in profile["settings"].items():
        game.play(setup, profile["bindings"])
        for name, move in moves.items():
            trial_id += 1
            trial = folder / f"trial-{trial_id:04}"
            trial.mkdir()
            game.play(profile["reset"], profile["bindings"])
            before = game.screenshot()
            before.save(trial / "before.png")
            for box in profile["crops"].values():
                rect(box, before.size)
            game.play(move["steps"], profile["bindings"])
            images = []
            start = time.monotonic()
            for ms in profile["sample_ms"]:
                time.sleep(max(0, start + ms / 1000 - time.monotonic()))
                images.append(game.screenshot())
            for i, image in enumerate(images):
                image.save(trial / f"{i}.png")
            baseline = read_pair(before, profile["crops"])
            rows = [read_pair(img, profile["crops"]) for img in images]
            result = verdict(baseline, rows)
            # Optional independent confirmation, e.g. HUD attack name or
            # dummy setting. Templates must come from the same UI scale.
            for check in [*profile.get("checks", {}).get(mode, []), *move.get("checks", [])]:
                actual = images[-1].crop(rect(check["box"], images[-1].size)).convert("RGB")
                with Image.open(config_dir / check["template"]) as template:
                    diff = ImageChops.difference(actual, template.convert("RGB"))
                if max(ImageStat.Stat(diff).mean) > check.get("tolerance", 8):
                    result = {"status": "inconclusive", "reason": f"failed HUD check: {check['template']}"}
                    break
            record = dict(setting=mode, move=name, evidence=trial.name, before=baseline,
                          readings=rows, **result)
            line = json.dumps(record, ensure_ascii=False)
            with (folder / "results.jsonl").open("a", encoding="utf-8") as f:
                f.write(line + "\n")
            print(line, flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--profile", type=Path, default=Path(__file__).with_name("example.json"))
    p.add_argument("--input", choices=("foreground","practice","window"),
                   help="Input backend (overrides T8_PRACTICE_INPUT)")
    cmd = p.add_subparsers(dest="command", required=True)
    cmd.add_parser("list")
    cmd.add_parser("character").add_argument("name", type=str.lower)
    cmd.add_parser("look").add_argument("png", type=Path)
    cmd.add_parser("restart", help="Perform a normal Practice restart (background by default)")
    cmd.add_parser("recall", help="Recall an existing Practice saved state (background by default)")
    cmd.add_parser("save", help="Overwrite the Practice saved-state slot (background by default)")
    cmd.add_parser("play").add_argument("sequence", help="KEYS:frames ... (use - for neutral)")
    cmd.add_parser("verify-input").add_argument("sequence", help="Facing-relative short combat input, e.g. f:1 f+2:1")
    opp = cmd.add_parser("opponent").add_subparsers(dest="action",required=True)
    record = opp.add_parser("record")
    record.add_argument("slot",type=int,choices=range(1,9))
    record.add_argument("sequence")
    opp.add_parser("start")
    opp.add_parser("stop")
    for verb in ("move", "setting"):
        cmd.add_parser(verb).add_argument("name")
    run = cmd.add_parser("scan")
    run.add_argument("folder", type=Path)
    run.add_argument("--move")
    args = p.parse_args()
    if args.input:
        os.environ["T8_PRACTICE_INPUT"] = args.input
    elif args.command in ("verify-input","opponent"):
        os.environ["T8_PRACTICE_INPUT"]="practice"
    elif args.command in ("restart","recall","save"):
        os.environ.setdefault("T8_PRACTICE_INPUT","practice")
    profile = json.loads(args.profile.read_text(encoding="utf-8"))
    if args.command == "list":
        print(json.dumps({key: list(profile[key]) for key in ("moves", "settings")}, ensure_ascii=False))
        return
    if args.command == "character":
        from characters import ROSTER, choose
        if args.name not in ROSTER:
            p.error("Available characters: " + ", ".join(ROSTER))
        menu = dict(menu="b", back="k", ok="j", up="w", down="s", left="a", right="d")
        print(json.dumps(choose(Game(), args.name, menu | profile.get("menu_bindings", {}))))
        return
    if args.command in ("verify-input","opponent") and os.environ["T8_PRACTICE_INPUT"]!="practice":
        p.error(f"{args.command} requires the practice backend")
    game = Game()
    if args.command == "opponent":
        from opponent import Opponent
        dummy = Opponent(game)
        print(json.dumps(dummy.record(args.slot,args.sequence) if args.action=="record"
                         else dummy.playback("playing" if args.action=="start" else "stopped")))
    elif args.command == "look":
        game.screenshot().save(args.png)
    elif args.command == "save":
        game.save_state()
    elif args.command == "restart":
        game.play([("v+j",3)],{})
    elif args.command == "recall":
        game.play([("c",3)],{})
    elif args.command == "scan":
        scan(game, profile, args.folder, args.move, args.profile.parent)
    elif args.command in ("play","verify-input"):
        steps = []
        for token in args.sequence.split():
            keys, frames = token.rsplit(":", 1)
            steps.append(("" if keys == "-" else keys, int(frames)))
        if args.command=="verify-input":
            from fight_input import FightInput
            print(json.dumps(FightInput(game.window).verified(steps,game.check)))
        else:
            game.play(steps, profile["bindings"])
    else:
        steps = (profile["moves"][args.name]["steps"] if args.command == "move"
                 else profile["settings"][args.name])
        game.play(steps, profile["bindings"])


if __name__ == "__main__":
    main()
