# Tekken 8 3.03.06 address migration — in progress

Steam build 27234463; executable SHA-256
`40143996CF07FBDC9232DFB9470F88B4EF5B9AF3035C8AA48B358D11125AE305`.
PE timestamp `0x6B180FFF`, SizeOfImage `0xA7B0000`.
Initial live process: PID 25092, module base `0x7FF7419A0000`.
Raw captures and the original INI are outside the repository in
`%LOCALAPPDATA%/Temp/opencode/tekken-address-migration-20261217-172027`.

## Practice handoff

Jin locally on the right, Kazuya on the left. The visible version is 3.03.06.
Original settings: Defense (2), standing block (1), counter off (0),
unlimited Heat (2). Switched to Offense through the menu; the settings
object changed mode from 2 to 0. Standing block, counter off and unlimited
Heat agreed with the visible menu. Restored the original settings after
the handoff.

| Item | Old RVA | New RVA | Evidence |
|---|---:|---:|---|
| Manager root | `959A320` | `95AD320` | Data-section scan; preserved `*root+10` manager, `+60` settings and `+68,8,88` rollback chain |
| HUD root | `9BE1D88` | `9BF5638` | Preserved `+30,+78` chain; `+68` distance matches the visible panel; `+44` blank (1000) |
| Input service key | `959A094` | `95AD094` | Key `52EE9A9E` resolves in the manager map |
| Input vtable | `8594E78` | `85A59F8` | Resolved pad object; foreground U produces `4000` at pad `+1C`, slot 0 stays neutral |
| Side/shortcut root | `9BDC7D8` | `9BF0068` | Right-side candidate reads 0 at `+4`; foreground I/U produce `8000/4000` at `+1A0`; side-switch test pending |

Unchanged preliminary layout checks: 32 rollback slots, stride `1C440`,
P2 offset `E220`, character offset `168`, counter `1824`, local pad slot
`3AC4`. All slots had Kazuya/Jin IDs 8/6 and consecutive counters
12635–12666. Native pad slots were 0/1.

The CLI handoff used an external profile with empty bindings: the bundled
example maps `u` to movement, whereas this trial requires physical U (jab).
`--input practice play "u:3 -:60"` acted on the local fighter. Bounded
close-range captures included a 30-frame approach and 10 neutral frames:

- Standing dummy: local move 1596, button 512; receiver outcome 12,
  damage 0 → 5. The visible panel reported high, 5 damage.
- Standing guard: local move 1596; receiver outcome 1 and damage remained 5.
- The pad returned to 0 after both runs. Settings were restored.

This passes the controls/settings handoff. No FA agreement is claimed:
the visible panel and sampler remained blank during these trials.

## INI discovery and production-reader checks

All RVAs below are module-relative. Ordinary fighter fields retain their
existing offsets; positive observations are listed separately below.

| Section/key | Old | Candidate/current | Evidence and status |
|---|---:|---:|---|
| MemoryAddressOffsets/player_data_pointer_offset | `959A320` | `95AD320` | QWORD chain `10,68,8,88`; production reader receives both characters |
| NonPlayerDataAddresses/opponent_side | `9BDC7D8` | `9BF0068` | Right-side Jin normalized to local P1 by the reader; selected-left control pending |
| SpatialCamera/view_state_pointer | `9BBA200` | `9BCDA80` | QWORD chain `1B8,38,0,D0,8`; double matrices readable, projection[0]=1.569685, view[15]=1 |
| VoiceIdentity/root_rva | `9BDDB18` | `9BF13D8` | Two-record vector; production identity reader returns `ok` |
| VoiceIdentity/vtable_rva | `85A3CA8` | `85B4F28` | Both objects match |
| VoiceIdentity/destructor_rva | `5C28600` | `5C34F30` | Vtable first QWORD matches; production guard passes |
| VoiceSteam/user_initializer_rva | `5C7DD40` | `5C8A590` | Exact initializer signature, SteamUser021 and named imports |
| VoiceSteam/user_context_rva | `978ACD0` | `979E310` | QWORD initializer reference, generation 2 and populated interface |
| VoiceSteam/networking_initializer_rva | `697C050` | `69891D0` | Exact signature, SteamNetworking006, user-interface imports |
| VoiceSteam/networking_context_rva | `97C35F8` | `97D6C38` | QWORD initializer reference; uninitialized in Practice |
| VoiceSteam/matchmaking_initializer_rva | `697C020` | `69891A0` | Exact signature, SteamMatchMaking009, user-interface imports |
| VoiceSteam/matchmaking_context_rva | `97C35E0` | `97D6C20` | QWORD initializer reference; uninitialized in Practice |
| VoicePeerTrace/call_a_rva | `69C7F72` | `69D4F32` | Unique exact production argument/call signature |
| VoicePeerTrace/call_b_rva | `69C7FED` | `69D4FAD` | Unique exact production argument/call signature |
| VoiceProfileTrace/entry_rva | `6A63410` | `6A703D0` | Unique exact production prologue |
| VoiceProfileTrace/overlay_call_rva | `6A634D0` | `6A70490` | Prefix/suffix match; RIP operand resolves to dialog |
| VoiceProfileTrace/dialog_rva | `8E11DE8` | `8E230E8` | Exact `steamid` string at the RIP target |
| VoiceLounge/world_rva | `9BBA200` | `9BCDA80` | Current world class is BP_PolarisBattleGameMode_C |
| VoiceLounge/name_blocks_rva | `99BC390` | `99CFC10` | Name(0)=None; class names decode |
| VoiceLounge/subsystem_rva | `9948200` | `995BAA0` | Object class LobbyGameInstanceSubsystem; active flag 0 in Practice |

The SteamNetworking006 initializer at `6989140` is the game-server variant,
using SteamGameServer_GetHSteamUser/FindOrCreateGameServerInterface. It is
not the user networking context. The selected initializers resolve both imports
to the named exports in steam_api64.dll.

The external probe uses the production GameReader, GameLog and
PlayerIdentityReader with a read-only process handle. It was compiled with
MSVC v143 (14.44), x64, C++20, assertions enabled. It starts a fresh GameLog
for every trial. Identity reads repeatedly returned `ok`, count 2, matching
platform-ID copies in each record. This Practice vector does not verify remote
online identity or audio.

### Strike trials and replay

`production-jabs.csv` contains 721 consecutive sampled frames, two normalized
players per frame; no counter gaps in this bounded run. The reader samples
rollback index 1 and the independent panel cache separately, not atomically.
The updated INI was loaded when the probe started.

| Trial | Frame | Receiver outcome | Local/remote native FA | Local HUD | Remaining-frame arithmetic |
|---|---:|---:|---|---:|---:|
| Jab block | 20961 | 1 | +1 / -1 | +1 | +1 |
| Jab hit | 21076 | 12 | +8 / -8 | +8 | +8 |
| Jab counter hit | 21188 | 10 | +8 / -8 | +8 | +8 |

Startup was 10; recovery was 27 for the attacking jab. Contact damage changes
were 0, +5 and +6 respectively. The 16-byte slot at fighter `+1CA0` passed
GameReader::decode_fa_slot and produced the opposite-signed pairs above.
Blank remains decoded 1000, distinct from invalid and zero. The initial handoff
screenshots were taken after recovery; subsequent synchronized capture observed
the numerical publications during contact and their return to blank.

Fresh replay text was generated from production snapshots. Both normal and
swapped orientations produced exactly these events:

```text
20962 +1
21076 +8
21188 +8
21300 -16
```

The first three event values were explicitly compared with the same-frame HUD
and opposite-signed native pair. **The final event is a reproduced discrepancy,
not a passing FA check:** the high jab against a crouching dummy had outcome 0,
native FA 1000 on both players and blank HUD at frames 21298–21300, while
GameLog/replay emitted -16. No FA algorithm fix was made during this migration.

Jin `f+4~f` on block: local moves 1891 → 1897, actionable endpoint 26,
native/HUD -1. Both replay orientations emit exactly `113 -1`.

### Throws

Production ThrowPlayerData reads remain valid with native widths. In separate
fresh probe sessions:

- Jin 1+3 without automatic escape: moves 2102/2103; receiver damage reaches
  35 after reset; acceptance and counter bytes stay 0. Production metadata
  reader finds four rules through the receiver's current move pointer.
- Automatic escape enabled: receiver acceptance changes to 1 in the throw,
  then receiver moves to 2104 and attacker to 2105, without new damage.
- Counter-hit throw plus automatic escape: attacker counter byte changes to 1;
  receiver acceptance changes to 1 and the same break transition occurs.
- Float animation values include fractional samples (for example 1.76196);
  they were not treated as integer game frames.

The metadata rule count and successful break target do not certify every
window endpoint. Ground selector `15E4` still requires positive defender-input
trials.

### Other helper changes

The save-confirmation branch was uniquely relocated by its second production
signature to `5CE9417`; the earlier instruction at `5CE93B8` matches
`33 C0 48 C7 45 07`. The optional toggle and its detection were updated;
the toggle itself has not been enabled/tested on this build.
Copies of the manager/side roots in characters, close_reset, fa_sweep and
opponent were updated. The native background restart completed repeatedly.
Quick Select's separate Lua vtable/build guard is still pending.

## Fight Lounge live migration

Same process (PID 25092), active Fight Lounge. GWorld resolved to a new world
object with class `BP_LobbyGameMode_Onl_C`; mode bytes `3EE/3EF` were both 1.
The initial sparse map had 38 occupied slots, including six beyond bit 31.
All 38 actors passed class, map-key/actor-key equality, display array count,
FName number and finite world-position checks. Platform counts were 23 Steam,
14 platform-1 and one platform-2 record. These are structural platform checks,
not user-confirmed participant identities.

The subsystem layout changed:

| Field | Old offset | 3.03.06 offset | Live distinction |
|---|---:|---:|---|
| Active byte | `1B1` | `1A9` | Old byte 0, candidate byte 1 in active lounge |
| Network object QWORD | `2A0` | `298` | Old pointer is LobbyWatch; new pointer is LobbyNetworkObject |

The new network object's room FString at `140` was nonempty, length 27,
capacity 32, and terminated. Local pawn class, LocalPlayers count 1,
world-position doubles, map layout and remote actor fields remained compatible.
The reader and synthetic fixture were updated together; a regression case
requires NotReady when the new flag is 0 even if the old flag is 1.
The current Lounge INI PE guard now matches the tested build and requires this
matching C++ reader.

The external **production LoungeReader probe** passed twice:

- First: `status=ok`, 36 participants, readable camera, 30 projected heads.
- Second: `status=ok`, 32 participants, readable camera, 26 projected heads;
  21 Steam candidates, ten platform-1 and one platform-2 non-Steam entries.
- Between the probes CE observed 38 allocated slots, three free slots,
  allocation words `FFFF3FFE,0000003F,00000000,00000000`. This exercises sparse
  holes and occupied entries above bit 31. Participants were leaving naturally;
  no controlled leave/rejoin or identity agreement is claimed.

Raw probe logs are external and contain private room/name data. The repository
report contains only aggregate results. Projection availability/counts do not
establish visual marker alignment or transport/audio operation.

Verification: lounge reader tests passed with assertions enabled; Release/x64
DLL built successfully with MSVC v143. The linker reported LNK4098 (LIBCMT
default-library conflict). No installation was performed. Same-process lounge
exit/stale-room suppression and controlled rejoin/restart remain pending.

## Player Match after a process restart

The user exited the game before this stage. Reattached to PID 32132;
module base remained `0x7FF7419A0000`, PE timestamp/size still match 3.03.06.
All roots were resolved anew; the earlier process's heap pointers were not
reused. This is not a same-process Fight Lounge exit test.

| Section/key or fixed field | Old | 3.03.06 | Evidence |
|---|---:|---:|---|
| VoiceCustomLobby/root_rva | `9BDCF40` | `9BF07D0` | New parent resolved after restart |
| Parent-to-owner QWORD | `640` | `648` | Owner/session chain at new offset; old offset does not yield the owner |
| owner_vtable_rva | `859BFB0` | `85ACAD0` | Live owner vtable |
| session_vtable_rva | `859BFA8` | `85ACD50` | Live session through owner `730`, then holder `0` |
| id_vtable_rva | `859BF08` | `85ACD28` | Session `8` ID object; valid 32-character PLM-prefixed key |
| member_vtable_rva | `859B720` | `85ACA68` | All three member records |
| VoicePeerTrace/steamclient_method_rva | `71E600` | `734A80` | Populated user networking interface slot 0, owned by steamclient64.dll |

CustomLobbyReader::Read and StillCurrent were both migrated to parent `648`.
The session map remains at `180/188`, with three records, valid back links and
sentinel termination. Every node key matched its record user key; both platform
string copies matched, with length 17. The new PE guard was enabled only after
these active structural observations.

Production custom-room probe: `status=0 count=3 current=1`, exit 0.
Production LoungeReader in the new process: `status=not-in-lounge`, exit 0.
Production PlayerIdentityReader: `ok`, count 3, matching platform-ID copies
for all three records. A separate read found all three identity-vector platform
IDs in the room roster. Participant identity/roles still need controlled online
confirmation; vector membership alone is not a selected fighting pair.

Networking context `97D6C38` now has generation 2 and a populated interface;
its initializer remains `69891D0`. Slot 0 resolves to steamclient64.dll `734A80`.
Steam client file version `11.23.65.88`, SHA-256
`669FA08E259277FBF5A1DFE15CE88AFE734E89151194304B44D92F418DCC985B`.
No trace hook was installed and this does not verify voice transport.

Custom-room tests passed with assertions enabled, including stale data,
mutation, roster departure, and a regression against using the old parent
offset in either Read or StillCurrent. Release/x64 DLL rebuilt successfully.
Build warnings: C4267 in console.cpp and LNK4098 default-library conflict.
No deployment.

### Same-process local exit

After the user left Player Match for the main menu, PID remained 32132.
The same owner object now had null QWORDs at `730` (holder) and `738`
(shared-pointer control block). The production custom-room probe returned
`status=1 count=0 current=0`, exit 4 (expected non-Ok diagnostic status);
the lounge probe returned `not-in-lounge`, exit 0.

The former session-ID object's string was no longer readable. A bounded scan
of executable data RVAs `9BF0000..9C00000` found no matching cached room string.
This validates suppression after local exit, but does not establish a retained
stale-string scenario.

### Different room in the same process

The user created a different Player Match room without restarting PID 32132.
The owner object stayed the same, while the holder, session and ID object
addresses all changed. The new bounded PLM-prefixed room key differed from the
previous room key. All owner/session/ID vtable guards matched the updated INI.
The production probe returned `status=0 count=1 current=1`, exit 0.
Thus local exit and a different-room entry are validated across fresh session
allocations. Controlled remote leave/rejoin and voice routing remain untested.

## Selected-left Practice and helper validation after restart

In PID 32132, selected-left Jin/Kazuya on Yakushima resolved through the new
fight chain with characters 6/8 in all 32 rollback records and side value 1.
The local HUD panel is `DISPLAY + (1 - side) * 38`: FA is panel `C`, distance
is panel `30`. The former fixed `44/68` locations only sampled the right panel.
Updated Practice.state/distance and the FA/speed samplers to use local_panel().
A physical jab on guard produced HUD `+1` at `DISPLAY+C`, while `+44` stayed 0.

Fresh production left-side jab replays emitted +1, +8, +8 at frames 1854, 1969,
2082. Each matched the same-frame local HUD/native publication and opposite
native sign. Both replay orientations agreed. The whiff at 2194 still emitted
-16 with HUD/native blank (1000), reproducing the previously documented issue.
The corrected external probe now selects the local HUD panel by side.

Jin's verified ff+2 (1851) transitioned to Heat run-in actions 403/410.
The capture changed from blank to +9/-9 at frame 225, with local HUD +9;
both replay orientations emitted +9 on that frame. Earlier attempts that
produced move 1660 were ordinary strikes and are not this evidence.

Foreground restart on the left observed shortcut latch values 0/4128/0 and
frame-counter reset from 8139 to 142. Background restart also succeeded.
verify-input passed `f:2 -:2 f+2:3`, including neutral boundaries.
A side-switching 2+4 throw changed facing 0 to 1 with side still 1;
restart changed facing back to 0 with side still 1 and distance about 1.97.
This crossover trial was selected-left, not the skill's selected-right control.

Quick Select object vtable moved from 85D80E0 to 85E93E0. Observed slot/character
fields 10/6/6 and then 5/12/12 at offsets 190/1C4/1C8. After updating the Lua
guard and vtable, staging slot 6 and confirming loaded Dragunov (15) against
Kazuya (8) through a fresh fight allocation. The regular character helper later
restored Jin (6). Quick Select subsequently loaded Jin versus Dragunov.

Dragunov PGR 1+2 produced tackle actions 2100/2101 and continuation 2172/2173.
No-input and attempted second-pad input captures kept ground_buffer at zero;
these do not validate its address. Automatic escape produced target actions
2093/2092 with acceptance byte 1, but still no positive ground selector.
The native Defense recorder currently stops at its HUD recognition guard on
the selected-left shortcut layout, before recording. Ground-selector trials
remain pending.

### Positive ground-selector control

Recorded Dragunov's forward approach, PGR 1+2 and ground 1 continuation into
previously unset Defense slot 2 through the visible menus. The automatic
recorder's initial HUD guard was not bypassed in repository code; foreground
menu input was used instead. Playback produced attacker/victim 2088/2089 and
ground continuation 2172/2173 with Jin as the local defender.

Four fresh production captures used defender input at frame 204: none, 1, 2,
and 1+2. At frame 205 the attacker's configured ground_buffer (15E4) changed
to 1, 2, and 3 respectively; the no-input control stayed zero after reset.
The victim's ground_buffer remained zero. Values persisted after key release
and into idle. The next restart reset the previous selector to zero at frame
31. Initial pre-reset samples retained the previous trial's selector, so those
samples were excluded from the no-input assertion. This positively validates
the configured offset, attacker ownership and defender-input interpretation.
Raw `defend-0..3` captures and logs are external. Playback was stopped after
each capture; Defense slot 2 now contains the test recording.

## Fight Lounge re-entry in PID 32132

After Practice, the user entered Fight Lounge without restarting. The production
LoungeReader probe returned `ok`, 32 participants, and a readable camera (28
projected heads). A separate live read observed both game-mode flags at 1,
subsystem active byte at 1, and a 34-slot sparse map with one free slot.
These reads were not simultaneous; their participant counts are not a
same-snapshot comparison. A fresh process-tagged baseline stores the current
world/mode/network pointers and room bytes privately in CE for the exit check.
Production CustomLobbyReader returned `status=1 count=0 current=0`, expected
diagnostic exit 4, suppressing the former Player Match room.
Raw output is external in `lounge-reentry.log` and
`custom-outside-lounge-reentry.log`. Projected-head counts do not validate
visible marker alignment.

### Same-process lounge exit with retained room data

The user returned to the main menu without restarting PID 32132. World and
game-mode pointers changed; subsystem and network pointers stayed unchanged.
The subsystem active byte at 1A9 remained 1. The baseline room's UTF-16 bytes
were still readable and byte-for-byte unchanged. Despite this retained state,
the production LoungeReader returned `not-in-lounge`, exit 0. Thus the current
world/game-mode guard suppresses the old roster even when the subsystem flag
and cached room data still look active. Production CustomLobbyReader also
returned `status=1 count=0 current=0`, expected diagnostic exit 4.
External logs: `lounge-exit-32132.log` and
`custom-after-lounge-exit-32132.log`.

### Different lounge in the same process

The user entered another Fight Lounge in PID 32132. The bounded UTF-16 room
key differed from the saved first-lounge baseline. World and game-mode objects
also changed, while the subsystem and network objects were reused. Both mode
flags and the subsystem active byte were 1. The sparse map had 33 slots and
zero free slots at observation.

Production LoungeReader returned `ok`, 33 participants, exit 0. Camera reading
succeeded with 24 projected heads; this is not visual alignment evidence.
Production CustomLobbyReader returned `status=1 count=0 current=0`, expected
diagnostic exit 4. This verifies room-key replacement through reused subsystem
and network objects, following the separately observed inactive-menu interval.
External logs: `lounge-different-32132.log` and
`custom-different-lounge-32132.log`. Controlled remote participant leave/rejoin
and audio routing remain untested.

## Selected-right crossover and visual spatial check

In PID 32132, selected-right Jin versus Kazuya had raw character slots 8/6,
side 0 and local facing 1. After approaching and executing the side-switching
2+4 throw, local facing changed to 0; restart restored facing 1. Side stayed
0 throughout. Distances were approximately 1.98 before, 1.94 after the throw,
and 1.97 after reset. Original mode/dummy settings were restored.

On the current arena (visibly different from the earlier Yakushima session),
an external production GameReader probe captured both double matrices and
CameraSnapshot::project results alongside two fresh guarding jabs and a ducked
whiff. The second block's projected receiver contact and attacker hitbox
coincided at NDC (-0.206, 0.291), approximately pixel (762,383) at 1920x1080.
The annotated screenshot places that point at the visible fist/guard contact.
On the whiff, the hitbox marker follows the extended fist above the crouching
opponent; the previous contact XYZ stays cached. The changing camera moves
that cached world's screen location, so screen-coordinate changes alone are
not fresh-contact evidence.

Screenshot acquisition intervals were 63/16/15 ms for block1/block2/whiff.
Nearest sampled projection ticks were 0.5/8/7.5 ms from their interval
midpoints. This supports visual alignment, not an exact render-frame timing
claim. Fresh contact coordinates changed at frame 5519 and remained unchanged
through the whiff; attack-hitbox coordinates changed throughout the attack.
The production reader presents local player first, unlike raw physical slots.
Settings were restored after the capture.

External evidence: `spatial-right.csv`, its `.spatial.csv` matrices/projections,
`spatial-shots.json`, and `projected-block2.png` / `projected-whiff.png`.
This verifies the production spatial math externally, not the installed overlay.

## Remaining work / deployment

The repository INI is **in progress, not deployed**. Both room PE guards now
match the actively observed 3.03.06 layouts and require the matching C++ changes.
The Steam client method was read through the initialized interface; trace-hook
installation/transport have not been tested.

Pending: controlled remote leave/rejoin and online identity/handshake/audio
with a compatible second client (the user currently has none); remaining
optional helper controls (including automatic Defense recording); installed
overlay checks and post-deployment restart.

Visual alignment was checked separately as described above.
The DLL has been built after both room-reader fixes but has not been deployed.
External probe/replay results do not validate the installed overlay.
The loaded installation was located at
`C:/Program Files (x86)/Steam/steamapps/common/TEKKEN 8/Polaris/Binaries/Win64/plugins/T8FrameOfDestruction.asi`.
It has not been replaced.
