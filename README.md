# mlkem-rtl

[![CI](https://github.com/Urvish-Kosta/mlkem-rtl/actions/workflows/ci.yml/badge.svg)](https://github.com/Urvish-Kosta/mlkem-rtl/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A side-channel-protected hardware accelerator for **ML-KEM** (FIPS 203), the NIST
post-quantum key-exchange standard. It performs every step of K-PKE decryption that
touches the secret key, using first-order masking, and runs as a peripheral of
[riscv-rv32im-core](https://github.com/Urvish-Kosta/riscv-rv32im-core).

<!-- results:start -->
| ML-KEM-768 decryption on the RISC-V core (cycles) | Accelerated part | With ciphertext unpacking |
|---|---|---|
| Plain C, no protection | 714,397 | 771,188 |
| Accelerator, no protection | 12,385 | 69,176 |
| **Accelerator, masked** | **21,559** | **78,350** |

- **Speed:** the masked accelerator is 33x faster than plain C on the part it replaces, and 9.8x end to end, where software unpacking now dominates.
- **Cost of protection:** +74% accelerator cycles, +74% LUTs and +127% flip-flops, mask generator included.
- **Leakage:** no first-order leak found in 102,400 simulated traces or in the glitch-aware tests. All 5 weakened variants are caught.
- **Size:** 1,959 LUTs, 1,643 flip-flops and 2 DSPs (Yosys estimate, 7-series).
<!-- results:end -->

Every number comes from a script in this repository. Full tables:
[docs/results/results.md](docs/results/results.md).

> **Scope.** Designed, simulated and synthesised with open-source tools. It has not
> been run on an FPGA or in silicon, and no real power traces were measured. It
> covers K-PKE decryption, not all of ML-KEM. Do not use it with real keys.

## Why

ML-KEM is replacing elliptic-curve key exchange. The mathematics is sound, but a
chip that computes with the key also leaks it through power consumption and
electromagnetic emission. Embedded devices, which attackers can hold in their
hands, need protection that fits in little area. This project builds that
protection and measures what it costs.

## How it works

The key is split into two random shares, and neither says anything about the key
alone. The hardware computes on each share and never lets them meet, except in one
small circuit designed for it.

```mermaid
flowchart LR
    CPU[RISC-V core] <--> BUS[Bus wrapper]
    BUS <--> MEM[(Five polynomial slots<br/>key shares, ciphertext,<br/>result shares)]
    MEM <--> BF[Butterfly<br/>NTT, inverse NTT,<br/>multiply-accumulate]
    MEM --> DEC[Masked decoder<br/>2 lanes]
    RNG[Trivium<br/>mask generator] --> DEC
    DEC --> MSG[Message shares]
    MSG --> BUS
```

- **One pipelined butterfly** does all polynomial arithmetic, with accumulation
  built into the multiplication at no extra cycles.
- **Two memory banks per polynomial**, mapped by address parity, supply two reads
  and two writes per cycle without conflicts.
- **Operands clear themselves** after use, so one share never overlaps a remnant of
  the other.
- **The masked decoder** turns the final threshold test into three carry chains
  built from masked AND gates.

Reasoning and rejected alternatives: [docs/design.md](docs/design.md).
Threat model, leakage tests and a leak found on the way:
[docs/side-channel.md](docs/side-channel.md).

## Getting started

Tested on Ubuntu 24.04. You need Verilator 5, a C++ compiler, GNU Make, Python 3
and, for the system test, a RISC-V GCC. No hardware is required.

```bash
sudo apt install verilator g++ make gcc-riscv64-unknown-elf
pip install -r requirements.txt
make test       # model, blocks, core, and decryptions on the RISC-V core
```

| Command | What it does |
|---|---|
| `make test` | All functional tests. Fetches the RISC-V core at a fixed commit |
| `make leakage` | Gate-level leakage tests, a few minutes |
| `make mutants` | Breaks the RTL on purpose; the tests must notice |
| `make synth` | Area with Yosys |
| `make report` | Rebuilds the result tables from the logs of all of the above |

## Using the accelerator

[sw/mlkem.h](sw/mlkem.h) is the driver. One term of the key-ciphertext product:

```c
hw_load(SLOT_S0, share0);  hw_load(SLOT_S1, share1);  hw_load(SLOT_U, u);
hw_run(OP_NTT, SLOT_U, 0, 0);
hw_run(OP_MAC, 0, 0, first);          // share 0
hw_run(OP_MAC, 0, 1, first);          // share 1
```

[sw/decrypt.c](sw/decrypt.c) is a complete example for ML-KEM-512, 768 and 1024.
The register map is at the top of [rtl/mlkem_mmio.sv](rtl/mlkem_mmio.sv).

## Repository layout

```
rtl/       Accelerator: butterfly, memories, core, masked decoder, mask generator, bus wrapper
soc/       Memory-map glue that attaches it to riscv-rv32im-core
sw/        Driver and decryption program
model/     Python reference model
tb/        Verilator testbenches
tests/     Checks of the reference model itself
leakage/   Gate-level simulator and the three leakage tests
scripts/   Generators, synthesis, reports
docs/      Design notes and generated results
```

## Limitations

- First order only: an attacker who combines two points of a trace is out of scope.
- The CPU, its memory and the bus are not protected. Software handles both shares.
- Masking does not stop fault attacks or attacks on the ciphertext check, and
  full ML-KEM decapsulation also needs masked hashing and re-encryption.
- Leakage results are simulations. Real devices add effects these do not model.

## Possible next steps

- Place and route on an open PDK, for real timing.
- Trace measurements on an FPGA board.
- Masked Keccak and sampling, towards full decapsulation.

## References

- NIST, [FIPS 203: Module-Lattice-Based Key-Encapsulation Mechanism Standard](https://csrc.nist.gov/pubs/fips/203/final)
- H. Gross, S. Mangard, T. Korak, *Domain-Oriented Masking*, 2016
- C. De Cannière, B. Preneel, *Trivium*, eSTREAM

## Author and license

Urvish Kosta. Released under the [MIT License](LICENSE).
