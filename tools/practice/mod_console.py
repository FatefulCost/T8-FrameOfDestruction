"""Read the installed overlay's MSVC x64 vector<string> console, without a PDB."""
import re
import struct
import pywintypes
import win32process as w


class Console:
    def __init__(self, handle):
        self.handle = handle
        modules = [m for m in w.EnumProcessModules(handle)
                   if w.GetModuleFileNameEx(handle, m).lower().endswith("t8frameofdestruction.asi")]
        base, = modules
        header = self.read(base, 4096)
        pe, = struct.unpack_from("<I", header, 60)
        sections, = struct.unpack_from("<H", header, pe + 6)
        optional, = struct.unpack_from("<H", header, pe + 20)
        matches = []
        for i in range(sections):
            entry = pe + 24 + optional + i * 40
            if header[entry:entry + 5] != b".data":
                continue
            size, rva = struct.unpack_from("<II", header, entry + 8)
            data = self.read(base + rva, size)
            for off in range(0, size - 23, 8):
                start, end, cap = struct.unpack_from("<QQQ", data, off)
                if not (0x10000 < start < end <= cap < 0x800000000000 and
                        32 <= end-start <= 32000 and cap-start <= 65536 and (end-start) % 32 == 0):
                    continue
                try:
                    if re.match(r"\[\d\d:\d\d:\d\d\.\d{3}\] ", self.string(self.read(end-32, 32))):
                        matches.append(base + rva + off)
                except (OSError, ValueError, pywintypes.error):
                    pass
        if len(matches) != 1:
            raise RuntimeError(f"Expected one initialized mod console, found {len(matches)}")
        self.addr, = matches

    def read(self, address, size):
        return w.ReadProcessMemory(self.handle, address, size)

    def string(self, data):
        ptr, _, n, cap = struct.unpack("<QQQQ", data)
        if not (0 < n <= cap and n <= 8192):
            raise ValueError("Invalid string")
        return (data[:n] if cap < 16 else self.read(ptr, n)).decode("utf8", "replace")

    def tail(self):
        start, end, _ = struct.unpack("<QQQ", self.read(self.addr, 24))
        size = min(end-start, 32*64)
        data = self.read(end-size, size)
        return [self.string(data[i:i+32]) for i in range(0, size, 32)]
