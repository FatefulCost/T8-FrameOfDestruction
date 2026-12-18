# Controlling TEKKEN 8 Practice from the CLI

## 3.03.06 migration status

`memory.py` and the combat input target in `fight_input.py` now use Steam
build 27234463. Settings and close-range hit/guard input passed the initial
[live handoff](../../dll/tests/address_checks_3_03_06.md).
The migration is in progress; the historical checks below describe 3.03.02.
Use a profile with empty `bindings` when sending physical keys such as
`u:3`: the bundled example instead maps `u` to the up direction.

`agent.py` connects to a running TEKKEN 8 game on Windows. It finds the visible window by process, sends keyboard input, and captures the window's client area. Use `look` and `play` to read and scroll the in-game move list, change dummy settings through the menus, and check the result in the next screenshot. Save input sequences in JSON to repeat a run.

## Quick start: read frame advantage from memory

### Combat input with another window in focus

In an active Practice fight on **3.03.02**, use `--input practice`. This backend writes the local fighter's battle-pad state, holds each chord for game frames, and releases to neutral. It does not activate the window, send desktop keystrokes, require a virtual controller, or require Cheat Engine to remain open. Leave the game running and unminimized. Example for **Kazuya on the right** against a standing guard:

```powershell
py agent.py --input practice play "a:60 -:8 a:3 -:2 s:2 a+s+i:4"
py agent.py --input practice look electric.png
```

The first `a` walks into range. The attack itself is `f, n, d, d/f+2`, with the diagonal and punch in one pad update. In two consecutive trials, the attacker's HUD changed from +1 on a blocked control jab to +5 on the electric while another window retained focus. To check a fresh trial, start `py memory.py watch --seconds 10` in a second terminal before entering the moves.

The backend handles combat directions, the four attack buttons, normal Practice restart (`V+J`), saving (`N`), and recall (`C`). General menu navigation still uses the foreground backend. `T8_PRACTICE_INPUT=practice` selects the same backend for callers of `Game.play`. The experimental `window` backend sends Win32 messages; the game did not accept these for combat. The older `foreground` backend remains the default for existing menu-driven scripts.

Run `py agent.py save` during a fight with menus closed to overwrite the single Practice save slot without taking focus. It pulses `0x80` on the shortcut latch to open the save dialog, `0x01` to select Yes, and `0x1000` to confirm. A background round trip on 3.03.02 (right-side Kazuya) saved at HUD distance 3.07, moved to 1.09, and recalled at 3.09.

For immediate saving in normal Practice on Steam build 26651490, attach Cheat Engine to the game, paste `save_without_dialog.cea` into Auto Assemble, choose **File → Assign to current cheat table**, and enable the entry. `N` then overwrites the slot directly; `py agent.py save` detects the toggle and sends only the save shortcut. Disable the entry to restore the confirmation. The toggle is process-local and must be enabled again after restarting the game.

Run `py agent.py recall` to send `C` without activating the game. It uses mask `0x40` on the same shortcut latch as restart. The game ignores it when the save slot is empty; it does not create a save or fall back to normal restart. With a populated slot, a background trial restored the saved distance of 1.04 from 3.39.

Run `py agent.py restart` for a normal background restart, or include `v+j:3` in `py agent.py --input practice play "v+j:3 -:8 u:3"`. These start from the configured restart position, not the remembered close-range slot. On 3.03.02 with the local player on the right, the shortcut latch is the DWORD at `*(M+0x9BDC7D8)+0x1A0`: `0x20` for `V`, `0x1000` for `J`, and `0x1020` for the chord. The driver pulses it, releases to neutral, and checks for a new battle clock. In live background trials, distance went from 3.60 and 1.06 to 1.97 in both cases; the clock dropped from 4239 and 140 to 40 respectively. Other sides and builds have not been verified.

**Address verification:** The 3.03.02 input service is looked up by the key at module RVA `0x959A094` in the manager at `*(*(M+0x959A320)+0x10)`. Its pad object has vtable RVA `0x8594E78`; combat reads `pad+0x18+4*slot`. This is upstream of the rollback input history (`player+0x2934`, `player+0x3FEC`). The driver refreshes the pad mask while held because the game's device polling can overwrite it. Verified on the right-side local slot; revalidate after a game update.

For TEKKEN 8 **3.03.02**, `memory.py` reads the Practice HUD and changes settings without menus or OCR. Start in an active Practice session. You need 64-bit Python, `pywin32`, and `psutil`. Run these commands from `tools/practice`:

```powershell
py memory.py state
py memory.py set --dummy stand --counter off
py memory.py set --counter on
py memory.py set --dummy block --counter off
py memory.py set --heat empty
py memory.py watch --seconds 10
```

`watch` prints a JSONL record whenever the frame advantage (FA) on the Practice HUD changes. Start it **before entering the move**; otherwise you may read the previous value or miss the result. `null` means the HUD shows `---`, not zero. To make a high jab whiff without changing distance, use `--dummy crouch`.

The pointer chains below were verified in one running game with Jin as the local fighter on the right. `*` dereferences a 64-bit pointer, and `M` is the base address of `Polaris-Win64-Shipping.exe`. The final numeric fields are signed 32-bit integers except for the one-byte Heat setting.

| Field | Address | Verified values |
|---|---|---|
| Settings base `S` | `*(*(*(M+0x959A320)+0x10)+0x60)` | Active dummy settings |
| Opponent action | `S+0x04` | `0` stand, `1` standing block, `3` crouch, `4` crouching block |
| Player counter hits | `S+0x40` | `0` off, `1` on |
| Player Heat (one byte) | `S+0x4C` | `default=0`, `active=1`, `unlimited=2`, `empty=3` |
| Practice HUD FA | `*(*(*(M+0x9BE1D88)+0x30)+0x78)+0x44` | `+8` on jab hit or counter hit (CH), `+1` on blocked jab, `−7` on blocked kick, `1000` when no number is displayed |

The HUD field was verified independently of `PlayerDataAddress.published_frame_advantage`. Use the HUD field when comparing against what the panel displays. Dummy and counter-hit settings were verified by performing attacks without opening the menu. These pointer chains have not yet been verified after switching sides or restarting the game process.

See [How the game calculates Practice HUD FA](hud-fa.md) for the calculation, publication path, and a live operand trace.

### Restart at point-blank range

In an active Practice session, run `py close_reset.py prepare --heat active` (or use `empty`, `unlimited`, or `default`). The command sets Heat through memory, performs a normal restart, walks the fighter up to the opponent once, and overwrites the Practice saved-state slot (`N`). It then backs away and checks that recalling the slot with `C` restores a HUD distance below 1.5.

For subsequent attempts, press **`C`** or run `py close_reset.py reset`. `V+J` still performs a normal restart. Prepare the slot again after changing the fighter or Heat mode: the game saves resources as well as positions. These keys assume the test setup's default bindings. `fa_sweep.py`, `fa_heat.py`, and `fa_contacts.py` prepare the slot automatically.

### Point-blank back-turned setups

```powershell
py close_reset.py prepare --back-turned opponent
py close_reset.py prepare --back-turned player
py close_reset.py reset
```

Choose **one** `prepare` command, then press `C` to repeat it. Preparation overwrites the single saved state, sets offense mode, default restart position, standing posture, no swap, default camera and the requested facing. When the player is back-turned, the dummy approaches using Stand and Follow; no movement input is sent to the player. Both presets leave the dummy standing. Keep the preset's direction and dummy settings active: restoring standing guard immediately after recall produced a front throw instead of a rear throw. `V+J` uses the selected facing at normal restart distance. Run `py close_reset.py prepare` for a fresh face-to-face slot.

On build 26651490 with Alisa vs. Jin, recall returned [Jin back-turned](../../artifacts/practice-restart-26651490/opponent-back.png) at distance 0.81 and [Alisa back-turned](../../artifacts/practice-restart-26651490/player-back.png) at 1.34. Alisa's `1+3` on Jin's back produced the [55-damage rear throw](../../artifacts/practice-restart-26651490/rear-throw.png); the front throw control did 35.

### Practice and restart settings map (3.03.02)

`py memory.py fields` prints the raw low-byte values. `py memory.py restart --player front --opponent back` changes the restart directions only; press `V+J` to apply. All offsets below are hexadecimal relative to the settings base `S` above. Map changes by running `py map_settings.py <snapshot-file>` before and after changing a single menu option in the same game session. The utility reports changed bytes and updates the snapshot. Changing a health limit can also clamp current health, so restore both after probing.

| Restart setting | Offset | Observed values |
|---|---:|---|
| Position | `24` | `1` default 1, `6` current player position, `0` not set. Current player position did not preserve the spacing between both fighters. |
| Player / opponent direction | `28` / `2C` | Front `0`, back `3`; left and right are the intervening menu choices. |
| Player / opponent posture | `30` / `34` | Standing `0`, lying face-up `1`; face-down is the third option. |
| Swap positions | `38` | No swap `0`, swap `1` |
| Camera position | `45A` | Unset `0`, opposite side `1` |
| Apply recorded state | `61` | Apply `1`, do not apply `0` |

| Training setting | Offset(s), player first where paired |
|---|---|
| Mode; opponent action; action after hit/block; action change threshold | `00`, `04`, `08`, `45B` |
| Ground technique; action after ukemi; get-up | `0C`, `457`, `10` |
| CPU difficulty; defense action interval | `14`, `20` |
| Counter hit; Rage; Heat | `40/44`, `5A/5B`, `4C/50` |
| Automatic health recovery; recovery limit; current health setting | `45E/45F`, `460/461`, `462/463` |
| Throw escape; neutral guard; input delay | `5C/5D`, `62`, `60` |
| Defense action slots 1–8 | Selection starts at `484`, frequency at `488`, stride `8` |
| Standing / crouching punishment slots 1–8 | Selection starts at `504` / `544`, frequency at selection `+4`, stride `8` |

Top-level scalar fields were identified by changing menu rows in the running game. Slot layout is inferred from sampled entries (defense 1–2, standing punish 1, crouching punish 7–8); these fields do not encode the recorded input stream. “Reset” is a menu action, not a persistent setting. This map is build-specific and does not enumerate every move-list choice or recording payload.

### Audit a selected fighter's frame advantage

All FA runners require `--character` and check the fighter's identity in memory **before** setting up the position. The local fighter must be on the right in this setup. Example from `tools/practice`:

```powershell
$fighter = 'jin'
$out = "../../artifacts/fa-$fighter-01"
py agent.py character $fighter
py fa_sweep.py $out --character $fighter --commands 1 --modes hit block
py fa_sweep.py $out --character $fighter
py fa_heat.py $out dash --character $fighter
py fa_contacts.py $out --character $fighter --moves '1+3'
py speed_probe.py $out normal --character $fighter --moves '1'
py sweep_report.py $out
```

Prepare a point-blank position before running `speed_probe.py`. `fa_heat.py` finds Heat Engagers in the catalog notes; `fa_contacts.py` identifies throws by `hitLevel`. To select commands explicitly, pass `--moves`. To test a counter hit on the last hit of a string, use `--last-hit '<string>' --spacing 40 80 120`.

`run.json` ties the output directory to a fighter and game build so runs do not mix. Standard inputs need no profile. Define special stances, timing, posture, and transitions in `profiles/<name>.json` using `character`, `stances`, `recipes`, `postures`, `timed_followups`, and `last_hit`. See `profiles/dragunov.json` for an example. A move that requires an undefined input is marked `needs_setup`.

### Switch the local fighter

From Practice with the menu closed, run `py agent.py character victor`. The command opens Quick Select, verifies the cursor position on the portrait, and checks the local fighter's `char_id` in memory after loading. It preserves the dummy, stage, and side. This was verified on 3.03.02 at 16:9 by switching from Victor to Jin and back. Run `py agent.py character ?` to list supported names. For a different keyboard layout, add `"menu_bindings":{"menu":"b","back":"k","ok":"j","up":"w","down":"s","left":"a","right":"d"}` to the profile and replace the keys with your bindings.

**Using memory (Cheat Engine, 3.03.02):** Open Quick Select and stay on the first player panel without opening the portrait grid. Load `quick_select.lua` in the CE Lua Engine. Call `practiceSelectSlot(10, 6, 28)` to switch from Jin to Victor, or `practiceSelectSlot(28, 30, 10)` to switch back. The arguments are the current portrait index, current `char_id`, and target portrait index. Portrait indices start at zero in a grid eight columns wide. Confirm both panels as usual.

Field `+0x190` of the object with vtable `Polaris-Win64-Shipping.exe+0x85D80E0` determines which fighter loads, even if the panel still shows the previous name. The script locates the object each time Quick Select opens. In one running process, changing only the index from `10` to `28` loaded the local fighter with `char_id=30`.

## Set up the screenshot and OCR workflow

1. From `tools/practice`, run `py -m pip install -r requirements.txt`. For `scan`, also install **Tesseract OCR** with English language data. Check that `tesseract --version` works in the same terminal.
2. Open Practice with the mod installed, in windowed or borderless mode. Enable numeric frame advantage for the **attacker** and the mod's FA labels. Set a fixed restart position for the fighters. Close the menu and choose one character, side, and key layout for the run.
3. Copy `example.json` to `local.json`. It contains sample commands and coordinates, not a move-list database. Set the physical keys in `bindings`, including your restart shortcut. `f` and `b` are relative to the starting side. Run:

   ```powershell
   py agent.py --profile local.json look practice.png
   py agent.py --profile local.json move 1
   py agent.py --profile local.json play "esc:3 -:15 down:3"
   py agent.py --profile local.json look menu.png
   ```

   If Windows does not give the game focus, switch to it within 10 seconds. Losing focus interrupts input. `play` also accepts menu keys: names in `bindings` take precedence; other names are interpreted as PyDirectInput key names.

4. Set `crops.hud` and `crops.mod` in client-area pixels as `[left, top, right, bottom]`. Each crop should contain **one signed number**. For floating text, set it to start near the fighters at minimum speed, and keep the distance and camera position consistent. Recheck the crops after changing resolution, scaling, or side. If your HUD theme indicates the sign by color alone, the current OCR cannot read it.

## Run a character scan

List the moves to test under `moves`. Include stance entries, movement, pauses, and Heat setup as needed. Each step is `["held+keys", duration]`; `""` releases all keys. Keys shared by consecutive steps stay held. Duration is measured in 1/60-second intervals on the system clock, **not in game frames**. For complex inputs, check the Practice input history first.

`settings` contains named input sequences that **start with the menu closed and return to the fight**. For example, to define `guard_all`, open the menu with `play`, take a screenshot with `look`, navigate to the guard setting, select an explicit value, and close the menu. Save the verified steps in `settings.guard_all`. The route depends on the language, last selected tab, cursor position, and key bindings. Check that it still works when applied a second time. `current: []` keeps the current settings. `reset` runs before each move and should restore distance, side, and resources without changing the selected dummy behavior.

```powershell
py agent.py --profile local.json list
py agent.py --profile local.json setting guard_all
py agent.py --profile local.json scan run-001 --move "d/f+1"
py agent.py --profile local.json scan run-002
```

`scan` tests each move under each setting and requires a new output directory. `sample_ms` specifies when to take screenshots relative to **the release of the final key**. OCR runs after the screenshots are captured. Extend the sampling window for long animations. For strings, the scan compares the last stable numbers rather than each contact. Split the string into separate tests to check an intermediate hit.

`results.jsonl` records the raw readings, test name, setting, screenshot paths, and status. For a `mismatch`, `delta = mod − hud`. Treat it as a candidate discrepancy until you verify it. A missing sign, an unstable reading, or a value unchanged from the previous attempt yields `inconclusive`. Knockdowns and other nonnumeric results are not treated as zero.

Sending an input does not confirm that the intended move or guard behavior occurred. For a visual check, add `"checks": [{"box":[10,20,110,40],"template":"jab-name.png","tolerance":8}]` to the move entry. To check a setting indicator, add `"checks":{"guard_all":[...]}` at the top level. Use an exact crop of a stable HUD element from the final frame with the same screen geometry; the template path is relative to the profile. A failed check yields `inconclusive`. Before expanding the scan, manually verify the first `match` and `mismatch` against the saved PNGs.
### Verify short combat inputs

`py agent.py verify-input "f:1 f+2:1"` sends one frame of forward, then one
frame of forward plus right punch. Forward/back are relative to the starting
facing. For a second forward press, specify the release: `"f:1 -:1 f+2:1"`.
Use up to 20 frames, with non-neutral first and last steps. The Practice
backend schedules against the battle clock, then compares every sampled
direction and button value in the local player's rollback history, including
the neutral boundaries. A mismatch or incomplete history fails the command;
it never silently retries. Success confirms the input, not a particular move.
Practice command history also shows the directions, buttons and durations.
### Record and play the opponent's commands

On 3.03.06, local HUD FA and distance use the selected side:
`DISPLAY + (1 - opponent_side) * 0x38`, then `+0x0C` / `+0x30`.
Both sides and selected-left restart have been checked. Quick Select's guarded
object vtable is `0x85E93E0`; a staged Dragunov selection was confirmed in battle.
The automatic Defense recorder still requires its recognized shortcut layout;
an empty recording setup on the left may fail its initial HUD check. Manual
recording/playback was used for the positive tackle-selector migration checks.

From `tools/practice`, in **Defense** mode:

```powershell
py agent.py opponent record 2 "2:4 -:8 2:4"
py agent.py opponent start
py agent.py opponent stop
```

`record` overwrites the specified native opponent action slot (1–8) and leaves
playback stopped. `f` and `b` use the opponent's facing at the start; `-` is
neutral. Durations are battle frames. Start and stop read the on-screen
Play/Stop legend before and after toggling, so repeated calls are idempotent.
Playback uses the game's enabled slots and their configured frequencies.

Tested with the local fighter on the right, Russian 16:9 HUD and keyboard
shortcut hints visible on 3.03.02. Start in battle with menus closed; the pause
menu should reopen on Training Settings, with the right pane selected and
scrolled to the top. On an unrecognized screen the command reports the step
it could not confirm. During playback Jin reproduced `2` for 4 frames, neutral
for 8, then `2` for 4. The native recorder also captured a leading `4` for one
frame from the `V+K` recording shortcut before that sequence; the command does
not trim the recording or certify that every frame is exact.
