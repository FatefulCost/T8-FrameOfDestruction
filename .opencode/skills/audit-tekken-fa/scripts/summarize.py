"""Render candidate discrepancies from an audit run without launching Tekken."""
import argparse
from collections import Counter
import json
from pathlib import Path


def summarize(folder):
    load = lambda name: json.loads((folder / name).read_text(encoding="utf-8"))
    meta = load("run.json")
    moves = [m["command"] for m in load("catalog.json")]
    raw = folder / "results.jsonl"
    modes = ("hit", "block", "counter")
    records = {}
    if raw.exists():
        for line in raw.read_text(encoding="utf-8").splitlines():
            r = json.loads(line)
            if r["mode"] in modes:
                records[r["command"], r["mode"]] = r
    counts = Counter(r["status"] for r in records.values())
    lines = [f"# {meta['character']} FA audit: screening results", "",
             f"Profile: {meta['profile']}. Catalog: {meta['source']}. "
             "Comparison: installed mod vs. the attacker's Practice HUD.", "",
             f"{len(moves)} catalog entries; {len(records)} recorded command/mode pairs. "
             f"Equal numbers: {counts['same_number']}; candidates: {counts['mismatch_candidate']}; "
             f"unresolved: {counts['unresolved']}; setup missing: {counts['needs_setup']}.", "",
             "| Command | Mode | Mod | HUD | Mod − HUD | Evidence |", "|---|---|---:|---:|---:|---|"]
    for (cmd, mode), r in sorted(records.items(), key=lambda item: -abs(
            (item[1].get("mod") or 0) - (item[1].get("hud") or 0))):
        if r["status"] == "mismatch_candidate":
            lines.append(f"| `{cmd}` | {mode} | {r['mod']:+} | {r['hud']:+} | "
                         f"{r['mod']-r['hud']:+} | [trial log](results.jsonl) |")
    lines += ["", "## Coverage", "", "| Command | Hit | Block | Counter enabled |", "|---|---|---|---|"]
    for cmd in moves:
        cells = []
        for mode in modes:
            r = records.get((cmd, mode), {})
            cells.append(r.get("reason") or r.get("status", "not attempted"))
        lines.append(f"| `{cmd}` | " + " | ".join(cells) + " |")
    (folder / "candidates.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    summarize(p.parse_args().folder)
