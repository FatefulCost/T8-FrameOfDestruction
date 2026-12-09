"""Initialize and check the manually reviewed move-execution ledger."""
import argparse
import json
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("init", "check"))
    parser.add_argument("folder", type=Path)
    parser.add_argument("--commands", nargs="+", help="Only for an explicitly scoped audit")
    parser.add_argument("--modes", nargs="+", choices=("hit", "block", "counter"))
    args = parser.parse_args()
    catalog = json.loads((args.folder / "catalog.json").read_text(encoding="utf-8"))
    commands = list(dict.fromkeys(m["command"] for m in catalog))
    if args.commands and set(args.commands) - set(commands):
        parser.error("Unknown command in scope")
    commands = args.commands or commands
    modes = args.modes or ["hit", "block", "counter"]
    path = args.folder / "execution.json"
    if args.action == "init":
        rows = {cmd: {mode: {"status": "pending"} for mode in modes} for cmd in commands}
        with path.open("x", encoding="utf-8") as f:
            json.dump(rows, f, ensure_ascii=False, indent=2)
        return
    rows = json.loads(path.read_text(encoding="utf-8"))
    errors = []
    for cmd in commands:
        cases = rows.get(cmd, {})
        verified = False
        for case in dict.fromkeys([*modes, *cases]):
            row = cases.get(case, {})
            status = row.get("status")
            if status == "not_applicable" and str(row.get("reason") or "").strip():
                continue
            evidence = row.get("evidence") or ""
            if (status == "verified" and str(row.get("identity") or "").strip()
                    and evidence and (args.folder / evidence).is_file()
                    and str(row.get("locator") or "").strip()):
                verified = True
            else:
                errors.append(f"{cmd} [{case}]: missing verified contact or justified inapplicability")
        if not verified:
            errors.append(f"{cmd}: no verified execution")
    if errors:
        print("\n".join(errors))
        raise SystemExit(1)
    print(f"Execution ledger checked: {len(commands)} commands. Review FA separately.")


if __name__ == "__main__":
    main()
