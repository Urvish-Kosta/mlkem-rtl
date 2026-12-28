#!/usr/bin/env python3
"""Synthesise a module to simple gates and write a flat text netlist.

usage: netlist.py TOP OUT [--rtl DIR] [--box MODULE]... [PARAM=VALUE]...

ram_bank instances stay as memories. --box keeps a module as an opaque cell, so
that only its input and output ports are visible to the analysis.

Format, one item per line (net 0 is constant 0, net 1 is constant 1):
  nets N | gate TYPE a b c y | dff d q ar name | bank re we raddr.. rdata.. waddr.. wdata.. wipe
  in NAME net.. | out NAME net.. | box NAME.port dir net..
Gates are in evaluation order.
"""
import collections
import json
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
RTL = ["butterfly", "zeta_rom", "ram_bank", "poly_ram", "masked_decoder", "poly_core"]

args = sys.argv[1:]
top, out = args.pop(0), pathlib.Path(args.pop(0)).resolve()
boxes, params, rtl = [], [], ROOT / "rtl"
while args:
    a = args.pop(0)
    if a == "--box":
        boxes.append(args.pop(0))
    elif a == "--rtl":
        rtl = pathlib.Path(args.pop(0)).resolve()
    else:
        params.append(a.split("="))
yosys = shutil.which("yosys") or shutil.which("yowasp-yosys") or sys.exit("no yosys")
js = out.with_suffix(".json")
js.parent.mkdir(parents=True, exist_ok=True)
sources = " ".join(str((rtl / f"{r}.sv").relative_to(ROOT)) for r in RTL)
chparam = "".join(f"chparam -set {k} {v} {top}; " for k, v in params)
keep = "".join(f"setattr -mod -set keep_hierarchy 1 *{m}*; " for m in ["ram_bank"] + boxes)
subprocess.run([yosys, "-q", "-w", ".*", "-p",
                f"read_verilog -sv -DSYNTHESIS {sources}; {chparam}hierarchy -top {top}; {keep}"
                f"proc; flatten; opt; memory; opt; techmap; simplemap; "
                # Enables and synchronous resets become gates, so the analysis sees them.
                f"dfflegalize -cell $_DFF_P_ 01 -cell $_DFF_PN0_ 01 -cell $_DFF_PN1_ 01; "
                f"techmap; simplemap; opt_expr; opt_merge; opt_clean; "
                f"write_json {js.relative_to(ROOT)}"], cwd=ROOT, check=True)
mods = json.loads(js.read_text())["modules"]
mod = mods[top] if top in mods else next(
    m for n, m in mods.items() if int(m["attributes"].get("top", "0"), 2))

ids = {"0": 0, "1": 1, "x": 0}


def net(b):
    return ids.setdefault(b, len(ids) - 1) if b not in ("0", "1", "x") else ids[b]


names = {}
for name, info in mod["netnames"].items():
    for i, b in enumerate(info["bits"]):
        if b not in names or info["hide_name"] == 0 and names[b].startswith("$"):
            names[b] = f"{name}[{i}]"
GATES = {"$_AND_": "ABY", "$_OR_": "ABY", "$_XOR_": "ABY", "$_NOT_": "AY", "$_MUX_": "ABSY"}
gates, seq, driver, users = [], [], {}, collections.defaultdict(list)
for cname, c in mod["cells"].items():
    t, p = c["type"], {k: [net(b) for b in v] for k, v in c["connections"].items()}
    if t in GATES:
        ins = [p[k][0] for k in GATES[t][:-1]]
        gates.append((t.strip("$_"), ins, p["Y"][0]))
    elif t.startswith("$_DFF_P"):
        seq.append(f"dff {p['D'][0]} {p['Q'][0]} {int(t == '$_DFF_PN1_')} "
                   f"{names.get(c['connections']['Q'][0], cname).replace(' ', '_')}")
    elif "ram_bank" in t:
        wipe = int(not re.search(r"WIPE=1'0|WIPE=1'b0", t))
        nets = p["re"] + p["we"] + p["raddr"] + p["rdata"] + p["waddr"] + p["wdata"]
        seq.append("bank " + " ".join(map(str, nets)) + f" {wipe}")
    elif t == "$scopeinfo":
        pass
    elif any(b in t for b in boxes):
        for port, nets in p.items():
            d = c["port_directions"][port]
            seq.append(f"box {cname}.{port} {d} " + " ".join(map(str, nets)))
    else:
        sys.exit(f"unexpected cell {t}")
for i, (_, ins, y) in enumerate(gates):
    driver[y] = i
need = [0] * len(gates)
for i, (_, ins, _) in enumerate(gates):
    for n in set(ins):
        if n in driver:
            users[driver[n]].append(i)
            need[i] += 1
ready, order = collections.deque(i for i, n in enumerate(need) if n == 0), []
while ready:
    i = ready.popleft()
    order.append(i)
    for u in users[i]:
        need[u] -= 1
        if need[u] == 0:
            ready.append(u)
assert len(order) == len(gates), "combinational loop"
with out.open("w") as fh:
    ports = [f"{'in' if v['direction'] == 'input' else 'out'} {k} " +
             " ".join(str(net(b)) for b in v["bits"]) for k, v in mod["ports"].items()]
    fh.write(f"nets {len(ids)}\n")
    for i in order:
        t, ins, y = gates[i]
        fh.write(f"gate {t} " + " ".join(map(str, (ins + [0, 0])[:3])) + f" {y}\n")
    fh.write("\n".join(seq + ports) + "\n")
print(f"{out.name}: {len(gates)} gates, {sum(s.startswith('dff') for s in seq)} flip-flops, "
      f"{sum(s.startswith('bank') for s in seq)} memory banks")
