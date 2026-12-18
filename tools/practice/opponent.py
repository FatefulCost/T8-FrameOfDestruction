"""Native Defense recording and playback on the Russian 16:9 Practice HUD."""
import time

from PIL import ImageStat
from fight_input import FightInput


class Opponent:
    def __init__(self, game):
        self.game = game
        self.f = FightInput(game.window)
        if self.f.p.fields()["mode"] != 2:
            raise RuntimeError("Select Defense in Practice training settings first")

    def image(self):
        im = self.game.screenshot()
        if abs(im.width/im.height-16/9) > .02:
            raise RuntimeError("Opponent controls require a 16:9 Practice HUD")
        return im.convert("RGB").resize((1100,619))

    def tap(self, mask, settle=.35):
        self.f.pulse_shortcut(mask,self.game.check,.045)
        time.sleep(settle)

    @staticmethod
    def pink(im,x,y):
        r,g,b = im.getpixel((x,y))
        return r>120 and r>2*g and b<r

    @staticmethod
    def state(im):
        # Keycaps on the Russian shortcut legend move when Play becomes Stop.
        def cap(x):
            return ImageStat.Stat(im.crop((x-4,588,x+4,597)).convert("L")).mean[0]
        if min(map(cap,(59,276,298)))<175:
            return None
        idle = min(cap(368),cap(474))>175
        running = min(cap(358),cap(464))>175
        return None if idle==running else ("playing" if running else "stopped")

    def wait(self, test, description):
        deadline = time.monotonic()+3
        while time.monotonic()<deadline:
            value = test(self.image())
            if value is not None and value is not False:
                return value
            time.sleep(.025)
        raise RuntimeError("Could not confirm "+description)

    def playback(self, wanted):
        current = self.wait(self.state,"Defense playback HUD (close menus and show shortcut hints)")
        if current!=wanted:
            self.tap(0x2020)
            self.wait(lambda im:self.state(im)==wanted,wanted+" playback HUD")
        return wanted

    def row(self,im):
        # First Training Settings tab, right pane scrolled to its top.
        if not self.pink(im,80,127) or min(im.getpixel((1037,110)))<170:
            return None
        for i in range(16):
            if self.pink(im,349,round(117+i*25.8)):
                return i
        return None

    def record(self,slot,sequence):
        steps = []
        for token in sequence.split():
            chord,count = token.rsplit(":",1)
            keys = [] if chord=="-" else chord.split("+")
            if any(k not in ("f","b","u","d","1","2","3","4") for k in keys) or int(count)<1:
                raise ValueError(f"Invalid opponent input: {token}")
            steps.append(("" if chord=="-" else chord,int(count)))
        if not steps or sum(n for _,n in steps)>1650:
            raise ValueError("Recording must contain 1–1650 battle frames")
        self.playback("stopped")
        self.tap(0x10)
        row = self.wait(self.row,"Training Settings right pane at the top")
        while row!=slot:
            delta = 1 if row<slot else -1
            self.tap(2 if delta>0 else 1)
            row = self.wait(lambda im: (row+delta if self.row(im)==row+delta else None),
                            "next opponent action row")
        self.tap(0x1000)
        def option(im):
            for i in range(3):
                if self.pink(im,721,round(117+(slot+i)*25.8)):
                    return i
            return None
        pos = self.wait(option,"slot options")
        if pos!=1:
            self.tap(2 if pos==0 else 1)
            self.wait(lambda im:option(im)==1,"Record option")
        self.tap(0x1000)
        self.wait(lambda im:self.pink(im,330,350),"recording instructions")
        self.tap(0x1000)
        # The white stopwatch is displayed in the armed state.
        self.wait(lambda im:min(im.getpixel((550,80)))>155 and not self.pink(im,330,350),
                  "opponent recording stopwatch")
        _,root = self.f.target()
        frame = self.f.clock(root)
        p = self.f.p
        side = p.unpack(p.pointer((0x9bf0068,))+4)
        opponent = next(root+i*0x1c440+side*0xe220 for i in range(32)
                        if p.unpack(root+i*0x1c440+0x1824,"<I")==frame)
        facing = p.unpack(opponent+0x3ab4)
        if facing not in (0,1):
            raise RuntimeError("Unknown opponent facing")
        bindings = {"f":"a" if facing else "d","b":"d" if facing else "a",
                    "u":"w","d":"s","1":"u","2":"i","3":"j","4":"k"}
        self.tap(0x2020,.08)
        # While actively recording, the multi-key legend is replaced by B: Finish.
        def recording(im):
            def level(x):
                return ImageStat.Stat(im.crop((x-4,588,x+4,597)).convert("L")).mean[0]
            return (min(im.getpixel((550,80)))>155 and level(59)>175
                    and level(125)<165 and level(238)<165)
        self.wait(lambda im:recording(im) or None,"active opponent recording")
        self.f.play(steps,bindings,self.game.check)
        self.tap(0x10)
        self.wait(lambda im:self.pink(im,330,314),"Save this movement: Yes")
        self.tap(0x1000)
        self.wait(lambda im:self.row(im)==slot,"saved slot in Training Settings")
        if p.fields()[f"defense_{slot}"]!=2:
            raise RuntimeError("Slot does not contain a recording")
        self.tap(0x10)
        self.wait(lambda im:self.state(im)=="stopped","stopped playback HUD")
        return {"recorded_slot":slot,"requested_frames":sum(n for _,n in steps)}
