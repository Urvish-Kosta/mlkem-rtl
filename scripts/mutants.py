#!/usr/bin/env python3
"""Break the RTL in known ways and confirm that the tests notice each one."""
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
MUTANTS = [  # (file, original, broken, test target)
    ("butterfly.sv", "37'd5039", "37'd5038", "butterfly"),
    # "rem > Q" would be an equivalent mutant: q is prime and both operands are
    # below q, so a nonzero product is never a multiple of q and rem never equals q.
    ("butterfly.sv", "(rem >= Q) ? rem_sub[11:0] : rem[11:0]", "rem[11:0]", "butterfly"),
    ("butterfly.sv", "(s >= Q)", "(s > Q)", "butterfly"),
    ("butterfly.sv", "sub_q(b, a)", "sub_q(a, b)", "butterfly"),
    ("butterfly.sv", "(x[0] ? Q : 13'd0)", "13'd0", "butterfly"),
    ("butterfly.sv", "u    <= inv4 ?", "u    <= inv3 ?", "butterfly"),
    ("poly_core.sv", "DRAIN = 3'd6", "DRAIN = 3'd4", "core"),
    ("poly_core.sv", "prev_pair[0] ? 12'd3329 - zeta : zeta", "zeta", "core"),
    ("poly_core.sv", "- 8'd1 - group", "- 8'd1 + group", "core"),
    ("poly_core.sv", "pair == 8'd128) begin", "pair == 8'd127) begin", "core"),
    ("poly_core.sv", "bf_b = a1_prev", "bf_b = a1", "core"),
    ("poly_core.sv", "w1 <= first_q ? '0 : acc_y", "w1 <= acc_y", "core"),
    ("poly_core.sv", "acc_x = share_q ? qx[W1] : qx[W0]", "acc_x = qx[W0]", "core"),
    ("poly_core.sv", "dy <= 12'd2496", "dy <= 12'd2497", "core"),
    ("poly_ram.sv", "sel <= rx_bank", "sel <= 1'b0", "core"),
    ("masked_decoder.sv", "sub_q(diff, 12'd833)", "sub_q(diff, 12'd832)", "core"),
    ("masked_decoder.sv", "|| (bit_idx == 4'd12)", "", "core"),
    ("masked_decoder.sv", "cr1 <= (p1 & q0) ^ rz", "cr1 <= (p1 & q0)", "core"),
    ("masked_decoder.sv", "borrow <= '0;", "", "core"),
]
survivors = 0
for n, (name, old, new, target) in enumerate(MUTANTS):
    work = ROOT / "build" / "mutant"
    shutil.rmtree(work, ignore_errors=True)
    shutil.copytree(ROOT, work, ignore=shutil.ignore_patterns("build", ".git"))
    path = work / "rtl" / name
    text = path.read_text()
    if text.count(old) != 1:
        sys.exit(f"mutant {n}: pattern {old!r} found {text.count(old)} times")
    path.write_text(text.replace(old, new))
    # A lint error is not a caught bug, so mutants build without -Wall.
    r = subprocess.run(["make", target, "VECTORS=20", "WARN=-Wno-fatal"], cwd=work,
                       capture_output=True, text=True)
    out = r.stdout + r.stderr
    ran = "butterfly: " in out or "poly_core MASKED" in out or "FAIL" in out or "bank conflict" in out
    if not ran:
        sys.exit(f"mutant {n} did not build:\n{out[-2000:]}")
    caught = r.returncode != 0
    survivors += not caught
    print(f"{'caught  ' if caught else 'SURVIVED'} {name}: {old} -> {new}", flush=True)
summary = f"MUTANTS caught={len(MUTANTS) - survivors} total={len(MUTANTS)}"
print(summary)
(ROOT / "build" / "mutants.log").write_text(summary + "\n")
sys.exit(survivors != 0)
