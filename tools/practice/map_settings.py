"""Compare a single Practice menu change against a settings snapshot."""
import argparse
from pathlib import Path

import psutil
import win32process

from memory import EXE, Practice, SETTINGS


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshot", type=Path)
    args = parser.parse_args()
    game, = (p for p in psutil.process_iter(["name"]) if (p.info["name"] or "").lower()==EXE)
    p = Practice(game, False)
    try:
        current = win32process.ReadProcessMemory(p.handle, p.pointer(SETTINGS), 2048)
        if args.snapshot.exists():
            old = args.snapshot.read_bytes()
            print(" ".join(f"+{i:03X}:{a}->{b}" for i,(a,b) in enumerate(zip(old,current)) if a!=b))
        args.snapshot.write_bytes(current)
    finally:
        p.handle.Close()
