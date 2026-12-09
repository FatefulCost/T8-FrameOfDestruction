"""Frame-clocked local combat input for the TEKKEN 8 3.03.02 Practice profile."""
import struct
import time

import psutil
import win32process

from memory import Practice, SETTINGS, DISPLAY


class FightInput:
    # Physical keys on the test rig, before facing-relative translation.
    masks = {"w":1, "s":2, "a":4, "d":8, "j":0x1000, "k":0x2000, "u":0x4000, "i":0x8000}

    def __init__(self, window):
        self.p = Practice(psutil.Process(win32process.GetWindowThreadProcessId(window)[1]), True)

    def clock(self, root):
        return max(self.p.unpack(root+i*0x1c440+0x1824,"<I") for i in range(32))

    def shortcut_latch(self):
        p = self.p
        ui = p.pointer((0x9bdc7d8,))
        if p.unpack(ui+4)!=0:
            raise RuntimeError("Background shortcuts are verified for a right-side local player only")
        latch = ui+0x1a0
        if p.unpack(latch)!=0:
            raise RuntimeError("Release the Practice shortcut buttons first")
        return latch

    def pulse_shortcut(self, mask, check, duration=.15):
        latch = self.shortcut_latch()
        try:
            end=time.monotonic()+duration
            while time.monotonic()<end:
                check()
                win32process.WriteProcessMemory(self.p.handle,latch,struct.pack("<I",mask))
        finally:
            win32process.WriteProcessMemory(self.p.handle,latch,b"\0"*4)

    def restart(self, root, check):
        """Pulse the Practice shortcut latch and verify a new battle clock."""
        if self.p.fields()["position"]==0:
            raise RuntimeError("Restart position is unset in Practice settings")
        # A previous restart can leave older counters in the 32-slot ring.
        # Start above that window so a counter drop is unambiguous.
        deadline=time.monotonic()+4
        while (before:=self.clock(root))<48:
            check()
            if time.monotonic()>deadline:
                raise RuntimeError("Practice clock is not advancing")
            time.sleep(.005)
        self.pulse_shortcut(0x1020, check)
        deadline=time.monotonic()+4
        while time.monotonic()<deadline:
            check()
            frame=self.clock(root)
            if frame<before:
                # Let the new round settle before sending the next move.
                while self.clock(root)<40:
                    check()
                    if time.monotonic()>deadline:
                        raise RuntimeError("Practice did not resume after restart")
                    time.sleep(.005)
                return
            time.sleep(.003)
        raise RuntimeError("Practice restart was not confirmed by the battle clock")

    def target(self):
        p = self.p
        p.pointer(SETTINGS)
        p.pointer(DISPLAY)
        manager = p.pointer((0x959a320,0x10))
        key = p.unpack(p.base + 0x959a094,"<I")
        bucket = p.unpack(manager+0x110,"<Q") + 16*(key & p.unpack(manager+0x128,"<Q"))
        first, node = (p.unpack(bucket+i,"<Q") for i in (0,8))
        sentinel = p.unpack(manager+0x100,"<Q")
        for _ in range(64):
            if not node or node==sentinel:
                break
            if p.unpack(node+16,"<I")==key:
                obj = p.unpack(p.unpack(node+24,"<Q")+16,"<Q")
                if p.unpack(obj,"<Q")!=p.base+0x8594e78:
                    raise RuntimeError("Unexpected Practice input device")
                side = p.unpack(p.pointer((0x9bdc7d8,))+4)
                if side not in (0,1):
                    raise RuntimeError("Unknown Practice side")
                root = p.pointer((0x959a320,0x10,0x68,8,0x88))
                local = (1-side)*0xe220
                slot = p.unpack(root+local+0x3ac4,"<B")
                if slot not in (0,1):
                    raise RuntimeError("Unknown local pad slot")
                return obj+0x18+4*slot,root
            if node==first:
                break
            node=p.unpack(node+8,"<Q")
        raise RuntimeError("Practice input device is not active")

    def save_state(self, check):
        _, root = self.target()
        # With the optional CE toggle, the save shortcut commits immediately.
        direct = self.p.unpack(self.p.base+0x5cde168, "<H")==0x61eb
        # The confirmation dialog runs on UI time, not the paused fight clock.
        self.pulse_shortcut(0x80, check)
        if not direct:
            time.sleep(.4)
            self.pulse_shortcut(0x01, check)
            time.sleep(.15)
            self.pulse_shortcut(0x1000, check)
        time.sleep(.35)
        frame = self.clock(root)
        deadline = time.monotonic()+2
        while self.clock(root)==frame:
            check()
            if time.monotonic()>deadline:
                raise RuntimeError("Practice did not resume after the save dialog")
            time.sleep(.01)

    def verified(self, steps, check):
        """Check a short, neutral-bounded burst against the player's rollback history."""
        _, root = self.target()
        side = self.p.unpack(self.p.pointer((0x9bdc7d8,))+4)
        player = root+(1-side)*0xe220
        start = self.clock(root)
        latest = next((player+i*0x1c440 for i in range(32)
                       if self.p.unpack(player+i*0x1c440+0x1824,"<I")==start), None)
        if latest is None:
            raise RuntimeError("Could not locate current player frame")
        facing = self.p.unpack(latest+0x3ab4)
        if facing not in (0,1):
            raise RuntimeError("Unknown facing")
        bindings = {"f":"a" if facing else "d", "b":"d" if facing else "a",
                    "u":"w","d":"s","1":"u","2":"i","3":"j","4":"k"}
        dirs = {"":32,"u":256,"d":4,"f":64,"b":16,"fu":512,"bu":128,"df":8,"bd":2}
        expected = []
        if not steps or not steps[0][0] or not steps[-1][0] or sum(n for _,n in steps)>20:
            raise ValueError("Use 1–20 frames, starting and ending with non-neutral input")
        for chord,n in steps:
            keys = chord.split("+") if chord else []
            direction = "".join(sorted(k for k in keys if k in ("f","b","u","d")))
            if n<1 or len(set(keys))!=len(keys) or direction not in dirs or set(keys)-bindings.keys():
                raise ValueError(f"Invalid verified step: {chord}:{n}")
            buttons = sum(256 << int(k) for k in keys if k.isdigit())
            expected.extend([(dirs[direction],buttons)]*n)
        # The newest ring slot may still be populated by the simulation.
        start = self.clock(root)-1
        self.play(steps, bindings, check)
        # Allow the game's input sampler to record release before reading the ring.
        released = self.clock(root)
        deadline = time.monotonic()+2
        while self.clock(root)<released+5:
            check()
            if time.monotonic()>deadline:
                raise RuntimeError("No post-input frames")
        end = self.clock(root)-1
        rows = {}
        for i in range(32):
            base = player+i*0x1c440
            frame = self.p.unpack(base+0x1824,"<I")
            if start<=frame<=end:
                pair = (self.p.unpack(base+0x2934),self.p.unpack(base+0x3fec))
                if self.p.unpack(base+0x1824,"<I")==frame:
                    rows[frame] = pair
        if end-start>=32 or end<=start or any(i not in rows for i in range(start,end+1)):
            raise RuntimeError("Input history incomplete; timing not verified")
        neutral = (32,0)
        actual = [rows[i] for i in range(start,end+1)]
        if actual[0]!=neutral or actual[-1]!=neutral:
            raise RuntimeError("Input history missing neutral boundary")
        first = next((i for i,v in enumerate(actual) if v!=neutral),len(actual))
        while actual and actual[-1]==neutral:
            actual.pop()
        actual = actual[first:]
        if actual!=expected:
            raise RuntimeError(f"Input mismatch: expected {expected}, sampled {actual}")
        return {"first_frame":start+first,"frames":actual,"verified":True}

    def play(self, steps, bindings, check):
        parsed=[]
        for chord,frames in steps:
            keys={bindings.get(k,k) for k in chord.split("+")} if chord else set()
            if keys=={"v","j"} and isinstance(frames,int) and frames>0:
                parsed.append((None,frames))
                continue
            if keys=={"c"} and isinstance(frames,int) and frames>0:
                parsed.append(("recall",frames))
                continue
            if not keys<=self.masks.keys() or not isinstance(frames,int) or frames<1:
                raise ValueError(f"Unsupported Practice input: {chord!r}. Use the save command to remember a state.")
            parsed.append((sum(self.masks[k] for k in keys),frames))
        addr,root=self.target()
        if self.p.unpack(addr)!=0:
            raise RuntimeError("Local pad is not neutral")
        try:
            for mask,n in parsed:
                check()
                if mask=="recall":
                    win32process.WriteProcessMemory(self.p.handle,addr,b"\0"*4)
                    self.pulse_shortcut(0x40,check)
                    # The rollback ring initially contains both pre-load and saved clocks.
                    time.sleep(.6)
                    continue
                if mask is None:
                    win32process.WriteProcessMemory(self.p.handle,addr,b"\0"*4)
                    self.restart(root,check)
                    continue
                begin=self.clock(root)
                deadline=time.monotonic()+2+n/15
                value=struct.pack("<I",mask)
                while self.clock(root)-begin<n:
                    if time.monotonic()>deadline:
                        raise RuntimeError("Practice frame clock stalled")
                    win32process.WriteProcessMemory(self.p.handle,addr,value)
        finally:
            win32process.WriteProcessMemory(self.p.handle,addr,b"\0"*4)
