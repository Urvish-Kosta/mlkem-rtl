# Side-channel protection

## Threat model

The attacker measures power or electromagnetic emission while the device decrypts and
knows the ciphertexts. The goal is first-order security: no single point of the trace
may depend on the key. Out of scope: combining several points, fault injection, and
leakage from the CPU, its memory or the bus.

The boundary is `poly_core`. The host must leave one idle cycle between transfers of
share 0 and share 1. The driver does so naturally.

## Rules the hardware follows

1. **One share at a time.** The NTT and multiplication by a public value are linear, so
   each share is processed on its own.
2. **Memories drive their outputs only when read.** Otherwise the selection logic after
   them would see both shares at once.
3. **Operand registers clear after use.** Otherwise share 1 would overwrite, or sit
   beside, a remnant of share 0.
4. **Shares meet only in the masked decoder**, which first re-shares both inputs with
   fresh random bits.
5. **Registers inside the masked AND never hold a value.** See below.

## How it is tested

All three tests work on the synthesised gate-level netlist.

| Test | Question | Model |
|---|---|---|
| `separation` | Can any wire outside the decoder depend on both shares? | Glitches and register transitions. Exhaustive over wires and cycles; one run is enough because control never depends on data |
| `probing` | Does anything one probe sees inside the decoder depend on the secret? | Glitches and transitions, statistical |
| `tvla` | Does total switching activity differ between a fixed and a random key? | Whole core, no noise added, no glitches |

Checking register inputs is enough for the first two: a wire inside a logic cone sees a
subset of what the cone's end sees, however the gates are arranged.

Each test is also run on variants with one protection removed, and must fail there. A
test that never fails proves nothing.

## A leak found during development

The first version of the decoder worked correctly and leaked. Its registers kept their
value in cycles when they were not needed, which is ordinary RTL style. A register that
holds feeds its own output back into its input logic. There, one probe could see the
masked product, all of its operands and the next carry share. From the first two it
could work out the random bit, and with that unmask the third.

The probing test reported it at once. The fix is that these registers take a new value
or clear in every cycle. The leaking version is kept as a permanent test case.

## What the results do not show

- They are simulations with simplified models. Coupling between wires, supply effects
  and memory internals are missing.
- `probing` and `tvla` are statistical. They can find leaks, not prove their absence.
- `tvla` uses one fixed key and one ciphertext.
- Synthesis must keep the registers. Retiming, or merging registers of different
  shares, would invalidate the analysis. Constrain the tool accordingly.
