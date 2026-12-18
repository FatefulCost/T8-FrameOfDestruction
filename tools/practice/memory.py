"""TEKKEN 8 Practice runtime settings and numeric HUD sampler (Windows x64)."""
import argparse
import json
import struct
import sys
import time

import psutil
import win32api
import win32process


EXE = "polaris-win64-shipping.exe"
# 3.03.06 (Steam 27234463). Each chain offset is dereferenced.
SETTINGS = (0x95AD320, 0x10, 0x60)
DISPLAY = (0x9BF5638, 0x30, 0x78)
SIDE = (0x9BF0068,)
DUMMY = {"stand": 0, "block": 1, "follow": 2, "crouch": 3, "crouch-block": 4}
HEAT = {"default": 0, "active": 1, "unlimited": 2, "empty": 3}
# Offsets relative to SETTINGS, identified by changing one menu row at a time.
# Only the observed low byte is needed for these settings.
FIELDS = {
    "mode":0, "dummy":4, "after_contact":8, "action_threshold":0x45b,
    "ground":0xc, "after_ukemi":0x457, "get_up":0x10, "cpu_level":0x14, "action_interval":0x20,
    "player_counter":0x40, "opponent_counter":0x44,
    "player_rage":0x5a, "opponent_rage":0x5b, "player_heat":0x4c, "opponent_heat":0x50,
    "player_regen":0x45e, "opponent_regen":0x45f, "player_health_limit":0x460,
    "opponent_health_limit":0x461, "player_health":0x462, "opponent_health":0x463,
    "player_escape":0x5c, "opponent_escape":0x5d, "neutral_guard":0x62, "input_delay":0x60,
    "position":0x24, "player_direction":0x28, "opponent_direction":0x2c,
    "player_posture":0x30, "opponent_posture":0x34, "swap":0x38, "camera":0x45a,
    "apply_record":0x61,
}
for group, start, count in (("defense",0x484,8), ("punish_stand",0x504,8), ("punish_crouch",0x544,8)):
    for i in range(count):
        FIELDS[f"{group}_{i+1}"] = start + 8*i
        FIELDS[f"{group}_{i+1}_weight"] = start + 8*i + 4


class Practice:
    def __init__(self, process, writable):
        self.handle = win32api.OpenProcess(0x410 | (0x28 if writable else 0), False, process.pid)
        self.base = win32process.EnumProcessModules(self.handle)[0]
        pe = self.base + self.unpack(self.base + 0x3C, "<I")
        if (self.unpack(pe, "<I"), self.unpack(pe + 8, "<I"), self.unpack(pe + 0x50, "<I")) != (
                0x4550, 0x6B180FFF, 0xA7B0000):
            raise RuntimeError("Unsupported game build; expected TEKKEN 8 3.03.06")

    def unpack(self, address, fmt="<i"):
        data = win32process.ReadProcessMemory(self.handle, address, struct.calcsize(fmt))
        return struct.unpack(fmt, data)[0]

    def pointer(self, chain):
        value = self.base
        for offset in chain:
            value = self.unpack(value + offset, "<Q")
            if not value:
                raise RuntimeError("No active Practice data")
        return value

    def state(self):
        cfg = self.pointer(SETTINGS)
        hud = self.unpack(self.local_panel() + 0x0c)
        return dict(dummy=self.unpack(cfg + 4), counter=self.unpack(cfg + 0x40),
                    heat=self.unpack(cfg + 0x4c, "<B"),
                    hud_fa=None if hud == 1000 else hud)

    def set(self, dummy=None, counter=None, heat=None):
        state = self.state()
        if state["dummy"] not in range(11) or state["counter"] not in range(4):
            raise RuntimeError(f"Unexpected Practice settings: {state}")
        for offset, value in ((4, DUMMY.get(dummy)), (0x40, {"off": 0, "on": 1}.get(counter))):
            if value is not None:
                addr = self.pointer(SETTINGS) + offset
                win32process.WriteProcessMemory(self.handle, addr, struct.pack("<i", value))
                if self.unpack(addr) != value:
                    raise RuntimeError("Setting was not applied")
        if heat is not None:
            if state["heat"] not in HEAT.values():
                raise RuntimeError(f"Unexpected Heat setting: {state['heat']}")
            addr = self.pointer(SETTINGS) + 0x4c
            win32process.WriteProcessMemory(self.handle, addr, bytes([HEAT[heat]]))
            if self.unpack(addr, "<B") != HEAT[heat]:
                raise RuntimeError("Heat setting was not applied")

    def local_panel(self):
        side = self.unpack(self.pointer(SIDE) + 4)
        if side not in (0, 1):
            raise RuntimeError("Unknown Practice side")
        return self.pointer(DISPLAY) + (1 - side) * 0x38

    def distance(self):
        return self.unpack(self.local_panel() + 0x30, "<f")

    def fields(self):
        base = self.pointer(SETTINGS)
        return {key:self.unpack(base+off,"<B") for key,off in FIELDS.items()}

    def write_field(self, key, value):
        addr = self.pointer(SETTINGS) + FIELDS[key]
        win32process.WriteProcessMemory(self.handle,addr,bytes([value]))
        if self.unpack(addr,"<B") != value:
            raise RuntimeError(f"Failed to apply {key}")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    cmd = p.add_subparsers(dest="cmd", required=True)
    cmd.add_parser("state")
    cmd.add_parser("fields", help="Read mapped Practice and restart settings as raw enum values")
    restart = cmd.add_parser("restart", help="Set facing on normal Practice restarts")
    directions = {"front":0,"left":1,"right":2,"back":3}
    for actor in ("player","opponent"):
        restart.add_argument("--"+actor,choices=directions)
    set_cmd = cmd.add_parser("set")
    set_cmd.add_argument("--dummy", choices=DUMMY)
    set_cmd.add_argument("--counter", choices=("off", "on"))
    set_cmd.add_argument("--heat", choices=HEAT)
    watch = cmd.add_parser("watch")
    watch.add_argument("--seconds", type=float, default=5)
    args = p.parse_args()
    if args.cmd == "set" and not (args.dummy or args.counter or args.heat):
        p.error("set requires --dummy, --counter or --heat")
    if struct.calcsize("P") != 8:
        p.error("Requires 64-bit Python")
    games = [g for g in psutil.process_iter(["name"]) if (g.info["name"] or "").lower() == EXE]
    if len(games) != 1:
        p.error(f"Expected one running game; found {len(games)}")
    practice = Practice(games[0], args.cmd in ("set","restart"))
    try:
        if args.cmd == "set":
            practice.set(args.dummy, args.counter, args.heat)
        if args.cmd == "restart":
            for actor in ("player","opponent"):
                name = getattr(args,actor)
                if name is not None:
                    practice.write_field(actor+"_direction", directions[name])
            print(json.dumps({k:v for k,v in practice.fields().items() if k.endswith("_direction")}))
            return
        if args.cmd != "watch":
            print(json.dumps(practice.fields() if args.cmd=="fields" else practice.state()))
            return
        start = time.monotonic()
        previous = object()
        while time.monotonic() - start < args.seconds:
            value = practice.state()["hud_fa"]
            if previous != value:
                print(json.dumps(dict(ms=round((time.monotonic() - start) * 1000), hud_fa=value)), flush=True)
                previous = value
            time.sleep(.005)
    finally:
        practice.handle.Close()


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as exc:
        sys.exit(str(exc))
