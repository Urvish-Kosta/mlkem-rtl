#!/usr/bin/env python3
"""Run every leakage experiment and check that each ends as expected.

The protected design must pass. Each weakened variant removes one protection and
must fail, which shows that the test is able to see that kind of leak."""
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
B = ROOT / "build"
TRACE_BATCHES = "400"      # x 256 traces
PROBE_BATCHES = "4000"     # x 256 simulations per group
log, failures = [], 0


def netlist(top, name, *extra):
    subprocess.run([sys.executable, "scripts/netlist.py", top, f"build/net/{name}.txt", *extra],
                   cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    return f"build/net/{name}.txt"


def run(what, expect, *cmd):
    global failures
    r = subprocess.run([f"build/{cmd[0]}", *cmd[1:]], cwd=ROOT, capture_output=True, text=True)
    if r.returncode not in (0, 1):
        sys.exit(f"{what}: tool error {r.returncode}\n{r.stdout}{r.stderr}")
    got = "PASS" if r.returncode == 0 else "FAIL"
    ok = got == expect
    failures += not ok
    line = f"LEAKAGE | {what} | expected {expect} | got {got} | {r.stdout.strip().splitlines()[-1]}"
    print(r.stdout.strip() + "\n" + line + ("" if ok else "   <-- UNEXPECTED") + "\n", flush=True)
    log.append(line)


for tool in ("separation", "probing", "tvla"):
    subprocess.run(["g++", "-O3", "-march=native", "-Wall", "-Wno-psabi", "-pthread", "-o",
                    f"build/{tool}", f"leakage/{tool}.cpp"], cwd=ROOT, check=True)

# A variant that restores the leak found during development: a masked product
# register that keeps its value, and so feeds back into its own logic.
hold = B / "rtl_hold"
shutil.rmtree(hold, ignore_errors=True)
shutil.copytree(ROOT / "rtl", hold)
text = (hold / "masked_decoder.sv").read_text()
old = "    cr0 <= (p0 & q1) ^ rz;"
assert text.count(old) == 1
(hold / "masked_decoder.sv").write_text(text.replace(old, "    if (run && phase) cr0 <= (p0 & q1) ^ rz;"))

box = ("--box", "masked_decoder")
run("Share separation, protected", "PASS", "separation", netlist("poly_core", "core_box", *box))
run("Share separation, operand clearing removed", "FAIL", "separation",
    netlist("poly_core", "core_nowipe", *box, "WIPE=0"))
run("Decoder probing, protected", "PASS", "probing", netlist("masked_decoder", "dec"), PROBE_BATCHES)
run("Decoder probing, input re-sharing removed", "FAIL", "probing",
    netlist("masked_decoder", "dec_noreshare", "RESHARE=0"), "200")
run("Decoder probing, one register holds its value", "FAIL", "probing",
    netlist("masked_decoder", "dec_hold", "--rtl", str(hold)), "200")
core = netlist("poly_core", "core")
run("Power t-test, protected", "PASS", "tvla", core, "build/vectors.txt", TRACE_BATCHES, "full")
run("Power t-test, decoder randomness off", "FAIL", "tvla", core, "build/vectors.txt", "8", "norng")
run("Power t-test, key not shared", "FAIL", "tvla", core, "build/vectors.txt", "8", "plain")
(B / "leakage.log").write_text("\n".join(log) + "\n")
print(f"{len(log)} experiments, {failures} unexpected")
sys.exit(failures != 0)
