SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c
VECTORS ?= 200
RTLDIR  ?= rtl
# UNUSEDSIGNAL is off because modular arithmetic discards carry bits by design.
WARN    ?= -Wall -Wno-UNUSEDSIGNAL
VERI    := verilator --cc --exe --build -O3 -CFLAGS -O2
CORE    := $(addprefix $(RTLDIR)/,butterfly.sv zeta_rom.sv ram_bank.sv poly_ram.sv masked_decoder.sv poly_core.sv)
TB      := $(CURDIR)/tb

RV      ?= riscv64-unknown-elf-
RVCORE  := build/riscv-rv32im-core
RVRTL   := $(addprefix $(RVCORE)/rtl/,include/riscv_pkg.sv core/regfile.sv core/alu.sv core/imm_gen.sv \
             core/control.sv mem/imem.sv core/mdu.sv core/bpu.sv core/core_pipe.sv)
SOCRTL  := $(CORE) rtl/trivium.sv rtl/mlkem_mmio.sv soc/dmem.sv
LEVELS  := 512 768 1024

.PHONY: all test model butterfly trivium core soc leakage mutants synth report clean
all: test
test: model butterfly trivium core soc

model:
	python3 scripts/gen_zeta_rom.py --check
	python3 -m pytest -q tests

butterfly:
	@mkdir -p build
	$(VERI) $(WARN) --top-module butterfly --Mdir build/bf $(RTLDIR)/butterfly.sv $(TB)/tb_butterfly.cpp > /dev/null
	build/bf/Vbutterfly

trivium:
	@mkdir -p build
	$(VERI) $(WARN) --top-module trivium --Mdir build/trivium rtl/trivium.sv $(TB)/tb_trivium.cpp > /dev/null
	build/trivium/Vtrivium

build/vectors.txt: scripts/gen_vectors.py model/mlkem_ntt.py
	@mkdir -p build
	python3 scripts/gen_vectors.py $@ $(VECTORS)

core: build/vectors.txt
	$(VERI) $(WARN) "-GMASKED=1'b1" -CFLAGS -DMASKED=1 --top-module poly_core --Mdir build/core1 $(CORE) $(TB)/tb_core.cpp > /dev/null
	$(VERI) $(WARN) "-GMASKED=1'b0" "-GWIPE=1'b0" -CFLAGS -DMASKED=0 --top-module poly_core --Mdir build/core0 $(CORE) $(TB)/tb_core.cpp > /dev/null
	build/core1/Vpoly_core build/vectors.txt | tee build/core.log
	build/core0/Vpoly_core build/vectors.txt | tee -a build/core.log

# Real ML-KEM decryptions on riscv-rv32im-core, with and without masking.
soc:
	@mkdir -p build/sw
	bash scripts/fetch_core.sh $(RVCORE)
	$(VERI) -Wno-fatal -Wno-lint --top-module core_pipe --Mdir build/soc_masked $(RVRTL) $(SOCRTL) $(TB)/tb_soc.cpp > /dev/null
	$(VERI) -Wno-fatal -Wno-lint -DUNMASKED --top-module core_pipe --Mdir build/soc_unmasked $(RVRTL) $(SOCRTL) $(TB)/tb_soc.cpp > /dev/null
	@rm -f build/soc.log
	@for l in $(LEVELS); do \
	  mkdir -p build/sw/$$l && python3 scripts/gen_soc_vectors.py $$l build/sw/$$l/vectors.h && \
	  $(RV)gcc -march=rv32im_zicsr -mabi=ilp32 -O2 -Wall -Werror -ffreestanding -nostdlib -fno-tree-loop-distribute-patterns -Wl,--no-warn-rwx-segments -Ibuild/sw/$$l \
	    -T $(RVCORE)/sw/common/link.ld $(RVCORE)/sw/common/crt0.S sw/decrypt.c -lgcc -o build/sw/$$l/a.elf && \
	  $(RV)objcopy -O binary build/sw/$$l/a.elf build/sw/$$l/a.bin && \
	  python3 $(RVCORE)/tools/bin2hex.py build/sw/$$l/a.bin build/sw/$$l/a.hex && \
	  t=$$($(RV)nm build/sw/$$l/a.elf | awk '$$3=="tohost"{print $$1}') && \
	  for m in masked unmasked; do \
	    build/soc_$$m/Vcore_pipe +hex=build/sw/$$l/a.hex $$t $$l $$m | tee -a build/soc.log || exit 1; done || exit 1; done

leakage: build/vectors.txt      # gate-level leakage tests; takes a few minutes
	python3 scripts/leakage.py

mutants: build/vectors.txt      # break the RTL on purpose; every break must be caught
	python3 scripts/mutants.py

synth:                          # Yosys area, Xilinx 7-series mapping
	python3 scripts/synth.py

report:                         # docs/results from the logs of the steps above
	python3 scripts/report.py

clean:
	rm -rf build
