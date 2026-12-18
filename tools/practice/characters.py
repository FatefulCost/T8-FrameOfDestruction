"""Practice Quick Select, using the 3.03.02 16:9 roster layout."""
import time

from memory import Practice


# (roster order, battle char_id), *not* numerically ordered in the UI.
ROWS = [
    "alisa:18 asuka:11 azucena:29 bryan:7 claudio:19 devil-jin:12 dragunov:15 feng:13",
    "hwoarang:4 jack-8:10 jin:6 jun:27 kazuya:8 king:2 kuma:23 lars:17",
    "law:1 lee:22 leo:16 leroy:26 lili:14 nina:21 panda:24 paul:0",
    "raven:31 reina:28 shaheen:20 steve:9 victor:30 xiaoyu:5 yoshimitsu:3 zafina:25",
    "eddy:33 lidia:34 heihachi:35 clive:36 anna:37 fahkumram:38 armor-king:39 miary-zo:40",
    "kunimitsu:41",
]
ROSTER = {s.split(":")[0]: (r, c, int(s.split(":")[1]))
          for r, row in enumerate(ROWS) for c, s in enumerate(row.split())}


def selected(img):
    """Pink top edge of the player cursor; ignore the portrait itself."""
    hits = []
    for r in range(6):
        for c in range(8 if r < 5 else 3):
            x, y = round(332 + 76.3 * c), round(366 + 43 * r)
            if not any(red > 145 and red > 3 * green and blue > 50
                       for red, green, blue in
                       (img.getpixel((x + dx, y + 20)) for dx in range(-39, -33))):
                continue
            for dy in range(-2, 3):
                pixels = [img.getpixel((x + dx, y + dy)) for dx in range(-20, 21, 4)]
                if sum(red > 145 and red > 3 * green and blue > 50
                       for red, green, blue in pixels) >= 9:
                    hits.append((r, c))
                    break
    return hits[0] if len(hits) == 1 else None


def choose(game, name, bindings):
    import psutil
    import win32process

    def frame():
        im = game.screenshot()
        if abs(im.width / im.height - 16 / 9) > .02:
            raise RuntimeError("Quick Select requires a 16:9 client")
        return im.convert("RGB").resize((1200, 675))

    def tap(key, settle=9):
        game.play([(key, 3), ("", settle)], bindings)

    def pink(im, x, y):
        r, g, b = im.getpixel((x, y))
        return r > 110 and r > 2 * g and r > 1.4 * b

    def menu_row(im):
        if min(im.getpixel((349, 145))) < 170:
            return None
        top = int(min(im.getpixel((349, 116))) < 170)
        rows = [i + top for i in range(16) if pink(im, 62, round(128 + 28.1 * i))]
        return rows[0] if len(rows) == 1 else None

    def expect(x, y):
        if not pink(frame(), x, y):
            raise RuntimeError("Unexpected Quick Select panel; selection stopped")

    pid = win32process.GetWindowThreadProcessId(game.window)[1]
    mem = Practice(psutil.Process(pid), False)
    tr, tc, target = ROSTER[name]
    try:
        pos = selected(frame())
        if pos is None:
            tap("menu", 30)
            row = menu_row(frame())
            if row is None:
                tap("back", 20)  # Previous tab's submenu may retain focus.
                row = menu_row(frame())
            if row is None:
                raise RuntimeError("Practice pause menu not recognized")
            delta = (12 - row) % 17
            for _ in range(min(delta, 17 - delta)):
                tap("down" if delta <= 8 else "up")
            if menu_row(frame()) != 12:
                raise RuntimeError("Quick Select menu entry not selected")
            tap("ok", 50)
            expect(100, 115)
            tap("ok", 50)
            pos = selected(frame())
        if pos is None:
            raise RuntimeError("Player's roster cursor not found")
        r, c = pos
        # Navigate horizontally on a full row, not the partial DLC row.
        if r == 5:
            tap("up")
            r -= 1
        for _ in range(abs(tc - c)):
            tap("right" if tc > c else "left")
        for _ in range(abs(tr - r)):
            tap("down" if tr > r else "up")
        if selected(frame()) != (tr, tc):
            raise RuntimeError(f"Roster cursor did not reach {name}")
        tap("ok", 30)
        expect(100, 115)
        tap("up")
        expect(105, 274)
        tap("ok", 25)
        expect(675, 115)
        tap("up")
        expect(680, 218)
        tap("ok", 90)
        deadline = time.monotonic() + 40
        while time.monotonic() < deadline:
            try:
                data = mem.pointer((0x95AD320, 0x10, 0x68, 8, 0x88))
                side = mem.unpack(mem.pointer((0x9BF0068,)) + 4)
                if side in (0, 1):
                    actor = mem.unpack(data + (0 if side else 0xE220) + 0x168)
                    if actor == target:
                        return {"character": name, "char_id": actor}
            except (OSError, RuntimeError):
                pass  # Practice objects are replaced while loading.
            time.sleep(.2)
        raise RuntimeError(f"Could not verify {name} in the loaded fight")
    finally:
        mem.handle.Close()
