#!/usr/bin/env python3
"""Synthesise each block with Yosys for Xilinx 7-series; write build/synth.json."""
import json
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
RTL = " ".join(f"rtl/{f}.sv" for f in ("butterfly", "zeta_rom", "ram_bank", "poly_ram", "masked_decoder",
                                         "poly_core", "trivium", "mlkem_mmio"))
yosys = shutil.which("yosys") or shutil.which("yowasp-yosys") or sys.exit("no yosys")
(ROOT / "build").mkdir(exist_ok=True)
out = {"version": subprocess.run([yosys, "-V"], capture_output=True, text=True).stdout.split(" (")[0]}
for label, top, masked in [("core_unmasked", "poly_core", 0), ("core_masked", "poly_core", 1),
                           ("full_unmasked", "mlkem_mmio", 0), ("full_masked", "mlkem_mmio", 1),
                           ("decoder_lane", "masked_decoder", None), ("trivium", "trivium", None)]:
    par = "" if masked is None else f"chparam -set MASKED {masked} {top}; "
    if top == "poly_core":              # the unprotected baseline has no operand clearing either
        par += f"chparam -set WIPE {masked} {top}; "
    subprocess.run([yosys, "-q", "-w", ".*", "-p",
                    f"read_verilog -sv -DSYNTHESIS {RTL}; {par}hierarchy -top {top}; synth_xilinx -family xc7 -flatten; "
                    f"check -assert; tee -q -o build/stat.json stat -json"], cwd=ROOT, check=True)
    mods = json.loads((ROOT / "build/stat.json").read_text())["modules"]
    assert len(mods) == 1, list(mods)
    cells = next(iter(mods.values()))["num_cells_by_type"]
    pick = lambda pat: sum(v for k, v in cells.items() if re.fullmatch(pat, k))
    out[label] = {"LUT": pick(r"LUT[1-6]"), "FF": pick(r"FD[RSCP]E"), "SRL": pick(r"SRL\w+"),
                  "LUTRAM": pick(r"RAM\d+\w*"), "DSP": pick("DSP48E1"), "BRAM": pick(r"RAMB\w+")}
    print(label, out[label], flush=True)
(ROOT / "build/synth.json").write_text(json.dumps(out, indent=1))
