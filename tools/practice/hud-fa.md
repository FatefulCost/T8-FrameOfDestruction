# Where Practice HUD frame advantage comes from

Target: `Polaris-Win64-Shipping.exe`, SHA-256
`b1b39950fb7c8cffa60fd8f51d4bd087d561bb78258e530106f884bb69a6456e`.
All code addresses below are RVAs in this executable.

## What the game calculates

On the calculation path in `0x196D880`, let A be its third argument and B its
fourth. These are fighter objects, not fixed attacker/defender labels. For
the number sampled by `memory.py`, the core operation is:

```text
invalid = false
a = remaining(A, B, &invalid, ..., mode=0)
b = remaining(B, A, &invalid, ..., mode=0)
FA_A = invalid ? 1000 : b - a
FA_B = FA_A == 1000 ? 1000 : -FA_A
```

`remaining` is a descriptive name for `0x196FE80`. At `0x196DC88` the
second return value is in EAX and the first in EBX; `sub eax,ebx` is followed
by conditional substitution of `1000` and a store at `0x196DCC1`. Positive
therefore means fewer frames remaining for the fighter whose panel is read.
The same routine then computes a **second** difference with mode 1 and
additional validity checks. That second output is not the `+0x44` field.

The per-fighter result is calculated from the current state, not by waiting
for two future inputs and timestamping them. On the common return path at
`0x1970314`, it is `clamp(selected_end - fighter[0x390] + correction, -999, 999)`.
The clamp applies to each operand, before subtraction. In mode 0 a decoded
`fighter+0x7B8` other than `1000` supplies the end directly. Otherwise the
helper examines entries reached via `[[fighter+0x3E0]+0x98]`; one fallback
is the dword at `[move+0x120]`. Branches can adjust for `fighter+0x868`
and `[move+0x12C]`. When bytes `+0x936` and `+0x444` are both set, the helper
counts increments of `+0x440` from `+0x3C4` to the selected end shifted
left 12 bits. Thus a single static move-duration subtraction is insufficient.

## From result to Python

| RVA | Evidence in the executable |
|---|---|
| `0x1964255` | Calls the calculator with two outputs initially set to `1000`. A false return takes a separate path; not every update publishes a fresh number. |
| `0x1964267`–`0x1964366` | Stores the first output at A `+0x1088`, negates it for B unless it is `1000`, and on publication copies the encoded slots to `+0x1CA0` on both fighters. Mode 1 goes to `+0x1CB0`. |
| `0x1964433`, `0x19644F9` | Separate invalidation paths explicitly reset both published FA slots to `1000`. |
| `0x190ED09`–`0x190ED1F` | Decodes `fighter+0x1CA0` with `0x180DA30` and writes the result at output `+0x0C`. Reading a raw dword from `+0x1CA0` is not equivalent. |
| `0x5F777BE`, `0x5F78ED6`–`0x5F78F07` | Builds the panel record, then copies it to the cache, with stride `0x38`. Python's `+0x44` is record 1, field `+0x0C` (`0x38 + 0x0C`). |

`memory.py state` reads this cached signed integer; only `1000` maps to
`null`. Zero is even advantage. Reading twice can return the same published
result; the value alone is not a contact event.

## Runtime cross-check (Cheat Engine MCP)

* With the HUD field at `0x1CEF8C2DB84` and module base `0x7FF69B700000`,
  the initial value was `1000`. A four-byte write watchpoint reported the
  post-write RIP `M+0x5F78EFB`. The writing instruction immediately before
  it was the 16-byte copy at `M+0x5F78EF6`.
* With the dummy set to standing block, an input sequence produced one
  captured subtraction: A=`0x1CC0ABD0090`, B=`0x1CC0AD10090`,
  EAX=`29`, EBX=`20`. At `0x196DCC1`, EAX was `9`; after the sequence
  `memory.py state` reported `hud_fa: -9`, consistent with the mirrored
  fighter's value. This does not identify which move connected.
* The dummy's original Follow setting was restored and the debugger detached.

The arithmetic and cache layout are identified for this executable. The
gameplay meanings of every command-table entry and invalidation flag, as well
as panel ownership across side swaps, were not established by this capture.

### Steve WR2: a calculated result is not necessarily published

Live Practice vs. Jin, right-side local Steve, normal hit or standing guard.
Frames are rollback counters within each restarted trial. The two fighter slots
come from the same rollback record; the panel cache was sampled separately.

| Branch | Frame | First-output work slot `+0x1088` | Published slot `+0x1CA0` | Attacker HUD sample |
|---|---:|---:|---:|---:|
| Engager hit, first reaction | 137 | +38 | 1000 | blank |
| Engager, first frame of the run | 192 | +9 | +9 | blank |
| Engager | 193 | +9 | +9 | +9 |
| Heat Dash on block, before dash | 147 | −2 | 1000 | blank |
| Heat Dash, dash entry | 161 | +5 | +5 | blank |
| Heat Dash | 162 | +5 | +5 | +5 |

At frame 137 Jin's decoded `+0x7E8` was 1. In `0x19644CD`–`0x196450A`,
a nonzero value in this field on either fighter branches to resetting the
published slot to `1000`. Clearing the condition does not copy the old work
slot back: at frame 172 both fields were zero but the published slot was still
blank. The next observed calculation at run entry published the signed +9/−9
pair. Do not equate `+0x10A8` (calculator success) with a displayable number.

An instrumented production monitor added +38 at action/timer `1522:21` vs.
`406:1` and revised it to +9 at `397:1` vs. `406:23`. Reaction 406 is not in
the mod's `is_heat_reaction` list. On block it created the ring at `1522:20`
vs. `405:1` but filled in +5 only at `1468:5` vs. `405:39` (rollback frame
197). The `ImpactFreeze`/`Endpoints` path waits for recovery endpoints;
the game had already published +5 at frame 161. These timings describe WR2
in these trials, not every Heat move.

After switching confirmed strike contacts to the readable native publication,
the same live WR2 trials produced a ring only at `1522:21 / 406:1`, then
`+9` at `397:1 / 406:23`. On guard the ring at `1522:20 / 405:1` received
`+5` at `396:1 / 405:7` (dash entry), rather than at the endpoint. The monitor
emitted one final console line for each. No action IDs are used for this test
of whether a value has been published.
