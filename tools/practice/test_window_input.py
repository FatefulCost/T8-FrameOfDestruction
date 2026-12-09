import os
import unittest

import pydirectinput
import win32api
import win32con as wc
import win32gui as gui

from window_input import WindowInput, capture_client


class WindowInputTest(unittest.TestCase):
    def test_delivery_without_activation(self):
        events = []
        def proc(hwnd, msg, vk, bits):
            if msg in (wc.WM_KEYDOWN, wc.WM_KEYUP):
                events.append((msg, vk, bits & 0xffffffff))
            return gui.DefWindowProc(hwnd, msg, vk, bits)

        cls = gui.WNDCLASS()
        cls.hInstance = win32api.GetModuleHandle(None)
        cls.lpszClassName = "PracticeInputTest"
        cls.lpfnWndProc = proc
        cls.hbrBackground = wc.COLOR_WINDOW + 1
        gui.RegisterClass(cls)
        before = gui.GetForegroundWindow()
        hwnd = gui.CreateWindowEx(wc.WS_EX_NOACTIVATE, cls.lpszClassName, "", wc.WS_POPUP,
                                  0, 0, 64, 32, 0, 0, cls.hInstance, None)
        try:
            gui.ShowWindow(hwnd, wc.SW_SHOWNOACTIVATE)
            driver = WindowInput(hwnd, os.getpid(), pydirectinput.KEYBOARD_MAPPING)
            for key in ("u", "left"):
                driver.keyDown(key)
                driver.keyUp(key)
            gui.PumpWaitingMessages()
            self.assertEqual(events, [(wc.WM_KEYDOWN, ord("U"), 0x00160001),
                                      (wc.WM_KEYUP, ord("U"), 0xc0160001),
                                      (wc.WM_KEYDOWN, wc.VK_LEFT, 0x014b0001),
                                      (wc.WM_KEYUP, wc.VK_LEFT, 0xc14b0001)])
            self.assertEqual(capture_client(hwnd).size, (64, 32))
            self.assertEqual(gui.GetForegroundWindow(), before)
        finally:
            gui.DestroyWindow(hwnd)
            gui.UnregisterClass(cls.lpszClassName, cls.hInstance)
