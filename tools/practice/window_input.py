"""Send keyboard transitions to one window without activating it."""
import ctypes

import win32api
import win32con
import win32gui
import win32process


class WindowInput:
    def __init__(self, hwnd, pid, scan_codes):
        self.window, self.pid = hwnd, pid
        self.KEYBOARD_MAPPING = scan_codes

    def check_target(self):
        if (not win32gui.IsWindow(self.window) or
                win32process.GetWindowThreadProcessId(self.window)[1] != self.pid):
            raise RuntimeError("The target window has closed")

    def _post(self, key, released):
        self.check_target()
        scan = self.KEYBOARD_MAPPING[key]
        extended = scan >= 1024 or key in ("up", "down", "left", "right", "printscreen",
                                           "prntscrn", "prtsc", "prtscr")
        scan &= 0x7f
        vk = win32api.MapVirtualKey(scan | (0xe000 if extended else 0), 3)
        if not vk:
            raise ValueError(f"No Windows virtual key for {key!r}")
        flags = 1 | (scan << 16) | (int(extended) << 24) | (0xc0000000 if released else 0)
        win32gui.PostMessage(self.window, win32con.WM_KEYUP if released else win32con.WM_KEYDOWN,
                             vk, ctypes.c_int32(flags).value)

    def keyDown(self, key):
        self._post(key, False)

    def keyUp(self, key):
        self._post(key, True)


def capture_client(hwnd):
    """Capture only the target's client pixels, even when another window covers it."""
    import win32ui
    from PIL import Image

    _, _, w, h = win32gui.GetClientRect(hwnd)
    src = win32ui.CreateDCFromHandle(win32gui.CreateDC("DISPLAY", None, None))
    dest = src.CreateCompatibleDC()
    bitmap = win32ui.CreateBitmap()
    try:
        bitmap.CreateCompatibleBitmap(src, w, h)
        old = dest.SelectObject(bitmap)
        try:
            if not ctypes.windll.user32.PrintWindow(hwnd, dest.GetSafeHdc(), 3):
                raise RuntimeError("Practice window capture failed")
            image = Image.frombytes("RGB", (w,h), bitmap.GetBitmapBits(True), "raw", "BGRX", 0, 1)
            if not image.getbbox():
                raise RuntimeError("Empty window capture; use windowed or borderless mode")
            return image
        finally:
            dest.SelectObject(old)
    finally:
        dest.DeleteDC()
        src.DeleteDC()
        win32gui.DeleteObject(bitmap.GetHandle())
