# Design notes

Each section gives the choice, the reason and what was given up.

## What is accelerated

Decryption computes `m = Compress(v - INTT(sum s_i * NTT(u_i)))`. Everything that
involves the secret `s` runs in hardware. Unpacking the ciphertext is public work and
stays in software.

## Butterfly and reduction

One pipelined butterfly (latency 5) serves all operations. Reduction is Barrett with
the constant 5039 = floor(2^24 / q). The quotient estimate is exact or one too small
for every product below q^2, so one conditional subtraction finishes it. The test
covers all q^2 operand pairs, not a sample.

*Alternative:* Montgomery reduction has a smaller second multiplication but needs
values or constants in Montgomery form. Barrett keeps every stored value a plain
residue, which makes shares easy to inspect.

## Scaling by halving

The inverse NTT must be scaled by 1/128. Each of its seven layers halves both outputs
instead, using (x + q)/2 for odd x. This costs a small adder per output and saves a
pass over all 256 coefficients.

## Memory without conflicts

A butterfly reads and writes two coefficients per cycle. Coefficient j is stored in
bank `parity(j)`, row `j >> 1`. The two indices of a butterfly differ in one bit, so
their parities differ and they never need the same bank. Simple memories with one read
and one write port are enough.

## Multiply-accumulate

A coefficient pair needs five multiplications. The last two depend on the first three
and are issued one pair later, which hides the pipeline latency and keeps the
multiplier busy every cycle. Two of the five additions would otherwise add zero, so
they take the old accumulator instead: accumulation costs memory but no cycles.

*Alternative:* Karatsuba needs four multiplications but more additions and storage.

## Layer boundaries

After each NTT layer the core waits 6 cycles for the last results. Overlapping the
layers would save about 4%, but would need a hazard argument for every pair of layers.

## Masked decoder

The last step asks whether a coefficient lies in [833, 2496]. That is not linear, so
the shares have to interact.

With `a = v - w0 - 833` and `b = -w1`, the answer is 1 exactly when `(a + b) mod q < 1664`.
Since `a + b < 2q`:

    bit = [a + b < 1664] xor [a + b < 3329] xor [a + b < 4993]

Each comparison is the sign of a sum, so it needs only a carry chain: one masked AND
per bit. The xor is free because it works on each share separately. This avoids a full
arithmetic-to-Boolean conversion followed by comparisons.

*Trade-off:* the chains are bit-serial, 28 cycles per pair of coefficients in two lanes.
That is small but makes decoding the longest single operation. More lanes would trade
area and randomness for speed.

## Attaching to the RISC-V core

The core instantiates its data memory by module name. `soc/dmem.sv` has the same name
and ports, adds the accelerator to the address map, and leaves the core's source
untouched. The core is fetched at a fixed commit so that cycle counts are repeatable.

## Mask generator

Trivium was chosen because it is small and has published test vectors. It stretches a
seed and creates no entropy. The program in this repository uses a fixed seed, which is
acceptable only in simulation.
