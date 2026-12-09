"""Summarize fa_sweep JSONL; keep execution/attribution separate from numeric equality."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re


def report(folder):
    rows = [json.loads(s) for s in (folder / "results.jsonl").read_text(encoding="utf8").splitlines()]
    moves = json.loads((folder / "catalog.json").read_text(encoding="utf8"))
    modes = ("hit", "block", "counter")
    seen = {(r["command"], r["mode"]): r for r in rows if r["mode"] in modes}
    meta = json.loads((folder/"run.json").read_text(encoding="utf8"))
    lines = [f"# {meta['character']}: Frame advantage in the installed mod and the Practice HUD", "",
             f"Command list: {meta['source']}. TekkenDocs frame advantage values are not used as a reference.",
             "Each attempt compares the final value in the mod console with the last value shown on the HUD.",
             "Matching values do not confirm that the intended move came out, especially for stances, throws, and multi-hit strings.",
             "", "| Mode | Attempts with input | Matches | Mismatches | Missing a fresh reading | Setup required |",
             "|---|---:|---:|---:|---:|---:|"]
    for mode in modes:
        counts = Counter(r["status"] for r in seen.values() if r["mode"] == mode)
        lines.append(f"| {mode} | {sum(counts.values())-counts['needs_setup']} | {counts['same_number']} | "
                     f"{counts['mismatch_candidate']} | {counts['unresolved']} | {counts['needs_setup']} |")
    lines += ["", "## Mismatches to retest", "",
              "| Input | Mode | Mod | HUD | Difference (mod − HUD) | Last move_id on this build |", "|---|---|---:|---:|---:|---|"]
    for r in seen.values():
        if r["status"] == "mismatch_candidate":
            ids = re.findall(r"move_id:(\d+)", " ".join(r["events"]))
            lines.append(f"| `{r['command']}` | {r['mode']} | {r['mod']:+} | {r['hud']:+} | "
                         f"{r['mod']-r['hud']:+} | {ids[-1] if ids else '—'} |")
    lines += ["", "## Command list coverage", "",
              "Cells show `mod/HUD`. A dash (`—`) marks a missing value. `setup` means no input was sent.", "",
              "| Input | hit | block | counter |", "|---|---|---|---|"]
    for move in moves:
        cells = []
        for mode in modes:
            r = seen.get((move["command"], mode))
            if not r:
                cells.append("not run")
            elif r["status"] == "needs_setup":
                cells.append("setup")
            else:
                cells.append("/".join("—" if r[k] is None else f"{r[k]:+}" for k in ("mod", "hud")))
        lines.append("| `" + move["command"] + "` | " + " | ".join(cells) + " |")
    if (folder / "contacts/report.md").is_file():
        lines[2:2] = ["[String gaps, throws against crouching opponents, and final-hit counter hits](contacts/report.md).", ""]
    if (folder / "heat/report.md").is_file():
        lines[2:2] = ["[Heat Engager without meter and with Heat Dash](heat/report.md).", ""]
    (folder / "report.md").write_text("\n".join(lines) + "\n", encoding="utf8")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path)
    report(ap.parse_args().folder)
