---
name: audit-tekken-fa
description: Run a live Tekken 8 Practice frame-advantage audit for a named character, reproduce differences between the installed mod and the training HUD, and save an English Markdown report with evidence.
---

# Audit a character's frame advantage

Input: a character name, optionally a subset of commands or situations. Output: `artifacts/fa-<character>-<steam-build>-<run>/report.md` and the raw trials it cites. If no character was specified, ask which one. A request to create or explain this skill is not a request to operate the game.

## Establish the baseline

1. Read `tools/practice/README.md`. Use 64-bit Windows Python and `tools/practice/requirements.txt`. Start with Tekken in Practice, menus closed, the mod loaded, and the attacker's frame-data panel enabled. Check the installed Steam build and record the mod version or ASI hash. `memory.py` rejects incompatible executables; if the address profile no longer matches, use the project's address-update workflow before testing.
2. Resolve the name against `tools/practice/characters.py` (`ROSTER`). The baseline driver currently expects the **local fighter on the right**. Use Quick Select to set the side if necessary. Select the requested fighter, verify the local `char_id`, and note the opponent, settings and stage. Preserve the original dummy, counter, Heat, throw-escape and speed settings for cleanup. `prepare` overwrites the Practice remembered-state slot.
3. Use TekkenDocs for the **commands and their prerequisites**, not as the FA oracle. Keep `catalog.json` and source URL with the run. Learn move IDs from this build; never reuse IDs to identify another build's moves. An unsupported name or missing catalog is a blocker, not a reason to run Dragunov instead.

## What counts as a completed audit

Unless the user explicitly narrows the scope, **execute every distinct catalog command**, including stance variants, just frames, Heat Smashes, Rage Arts, throws and situational moves. Do not silently narrow the scope to inputs supported by the baseline driver. Once `catalog.json` exists, initialize the run's ledger with `py .opencode/skills/audit-tekken-fa/scripts/coverage.py init $out`. It starts every command's hit, block and global-counter cases as pending. For an explicitly scoped run only, pass the same `--commands` and/or `--modes` to both `init` and `check`.

For **every** trial, verify the executed move independently of the FA comparison. Use the actual attacker, current-build transitions, contact level/order, defender reaction, damage/chip or an identifiable animation. Compare against the likely fallback (standing button, single-forward attack, ordinary rather than electric version, string prefix). A shared block number, `same_number` or even a mismatch is not proof of identity. For a non-attacking command, verify the stance/movement/taunt itself with a state trace or video; no numeric FA is expected.

Record a verified case in `execution.json`, for example `{"status":"verified","identity":"Raiden mid, 14 damage; single-forward control was high, 8 damage","evidence":"diagnosis/trials.jsonl","locator":"raiden-roll / stand"}`. Use actual relative evidence paths and unique row locators. Add required named cases under each command (e.g. `heat-dash-block`, `throw-break`, `raiden-to-sen-hit`); keep them separate from baseline counts. Use `not_applicable` with a mechanical `reason` only for an impossible **condition** (e.g. blocking an unblockable). Every command still needs a verified execution. Missing recipes, whiffs, wrong moves, ambiguous identity and missing resources stay pending.

## Run and resume the screen

PowerShell, from the repository root (replace the example values):

```powershell
$fighter = 'jin'
$out = "artifacts/fa-$fighter-<steam-build>-01"
py tools/practice/agent.py character $fighter
py tools/practice/memory.py state
py tools/practice/fa_sweep.py $out --character $fighter --commands '1' --modes hit block
```

All runners require `--character` and check the loaded local fighter before issuing setup inputs. Check the initial trial's HUD transition, actor-tagged mod event and actual contact before continuing. Then run:

```powershell
py tools/practice/fa_sweep.py $out --character $fighter --modes hit block counter
py .opencode/skills/audit-tekken-fa/scripts/summarize.py $out
```

The runner prepares one point-blank snapshot, restores it before each input, and appends JSONL incrementally. On focus loss, resume the same command with the same folder and build. Use `--docs-slug` for a different site spelling. For a character-specific input, provide `--recipes path/to/recipes.json`: e.g. `{"1,2,1":[["1",3],["",6],["2",3],["",15],["1",3]]}`. Validate timing on the selected fighter. Use a fresh repeat folder for reruns, including previously skipped rows; the baseline folder skips recorded pairs. **Do not test whiff FA**: Practice shows `---` (`1000` in memory), not zero.

## Cover cases the baseline cannot establish

- **Recover failed inputs before continuing to a verdict.** Treat each pending row as a work item. Inspect what `fa_sweep.sequence()` actually emits and compare with the game's input history and action-frame trace at 1×. Use a rollback-frame-clocked probe for precise inputs. Vary one timing at a time (neutral length, button overlap, second-forward lead, stance-entry hold, finisher delay); record successful and failed controls. Save working recipes in the fighter profile or run folder and replay in a fresh folder under the original conditions. If the driver lacks a needed setup, add a scenario or execute it through Practice controls and capture the evidence. A failed baseline pass is not the end of the audit.
- **Reina regression controls** (starting points, not build-independent timings): `f,n,d,df:2` worked as forward 2 frames, neutral 1, down 1, then **down-forward + 2 together** for 3. Verify with empty Heat so automatic conversion cannot mask bad timing; check 23 damage and 4 chip against current-build controls. For `f,F+2`, hold the second forward for 2 frames **before** adding `2`; distinguish Raiden's mid from the fallback high `f+2`. For `f,F+2~F → SEN.3`, release `2` after 3 frames, keep forward held for another 22 or 32, then press `3`. Direct `f+3 → SEN.3` instead worked with a 3-frame entry and 4 or 10 neutral frames. Verify each other SEN follow-up separately. When a route is in scope, require its entry and finisher in the **same trace**; direct stance entry cannot stand in for Raiden entry.

- **Strings and stances:** check the last hit actually occurred using current-build move transitions, hit level, damage and defender reaction. A matching number after a dropped input does not establish coverage. For last-hit-only CH, make earlier hits miss or block, then demonstrate that only the target hit produced a CH reaction. A global counter toggle alone is insufficient.
- **Throws:** use the required posture (e.g. crouching for crouch grabs), angle, mount or prior contact. Test completed throws and successful breaks separately. Require a break event or verified escape animation and damage trace; enabling auto-escape does not prove a break. Match its FA to the break event, and report any extra label separately.
- **Heat Engagers:** identify this fighter's Engagers in the catalog notes. Test empty Heat, active Heat without dash, and active Heat with forward held for the dash; include block as well as hit. Use `close_reset.py prepare --heat empty|active` (choose one value) to rebuild the snapshot when resources change. Record both early and final publications: a temporary block value can be corrected to +5. Check Rage, walls, wake-up and other prerequisites where the move needs them.
- **Heat Smash is a separate mandatory case.** Inventory every Smash and variant from the fighter's catalog, including stance-only Smashes (Reina: `H.2+3` and `H.WRA.d+3+4`). Prepare a snapshot with Heat **active**, recall it and verify Heat is live before **each** trial. Issue the actual Smash input directly; do not prepend Heat Burst to an already-active snapshot. For a stance variant, establish and prove the required stance first. Capture pre/post Heat, distinctive Smash animation or transitions, actual hit/guard reaction and final HUD/mod publications through recovery. Test hit, block and counter where applicable. An Engager, Heat Dash, Heat activation, ordinary `2+3` or another Smash is not coverage for the requested variant.
- `py tools/practice/fa_heat.py $out dash --character $fighter` discovers Heat Engagers from that fighter's catalog notes. Repeat with `empty` and `active`. `py tools/practice/fa_contacts.py $out --character $fighter` selects throw entries; pass `--last-hit '<string>'` to probe a specific string at several distances instead. Inspect actual posture, damage, transitions and outcome. For special inputs use the selected fighter's `profiles/<character>.json` or `--profile PATH`; no other fighter's stance or move IDs are inherited. Keep special-case rows separate from baseline counts.
- **Speed:** the general sweep uses wall-clock input timings; run it at 1×. Use acceleration only with a game-frame-clocked driver (see `speed_probe.py`), after checking the same input and event sequence at both speeds. Measure actual rollback frames per real second. Reproduce candidates at 1× and restore the original speed.

## Confirm and report

`candidates.md` is an English screening summary, **not** a confirmed bug list. Rerun each distinct candidate at 1× with `--commands`, `--modes` and `--evidence` in a fresh folder. Keep the same character, distance, posture and resources. Inspect `hud_trace`, all mod events (including late corrections), and screenshots. Pair the same attacker, contact and final recovery stage. Keep `KND`/`JGL` versus a number as a display difference, not a signed delta. Mark failed reproductions, ambiguous timings and missing values as such.

Write **`report.md` in English**, even if no differences reproduce. Include:

- Character/opponent, side, build, mod identity, catalog link, speed and exact tested conditions.
- Counts by mode: attempted, equal, confirmed differences, pending candidates, unresolved, skipped. Distinguish unique moves from trials. State remaining setup gaps by name.
- A table `Command | Condition | Mod | HUD | Δ (mod − HUD) | Repeats | Evidence`, with relative links to the raw logs/screenshots. Include current-build move IDs only as supporting evidence.
- Minimal reproduction steps for each distinct issue. Explicitly say “no discrepancies observed in the tested cases” if appropriate; do not imply untested moves passed.

Before reporting completion, run `py .opencode/skills/audit-tekken-fa/scripts/coverage.py check $out` for the agreed scope and link `execution.json` from the report. The checker verifies the ledger and evidence references; the auditor must inspect the evidence and reconcile the FA outcomes separately. Continue resolving missing rows. If an external blocker actually prevents further testing, save the partial evidence and report **incomplete**, naming each outstanding command/condition, what was tried and what is needed to resume. Never call a sweep complete just because all rows were visited. Restore settings and speed and link the report.
