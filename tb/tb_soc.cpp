// Runs a program on riscv-rv32im-core with the accelerator attached. The program
// ends by storing to tohost (1 = pass) and reports cycle counts at 0x50000000.
#include <cstdio>
#include <cstdlib>
#include "Vcore_pipe.h"
#include "verilated.h"

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);         // +hex=FILE
    if (argc != 5) return 2;                    // +hex, tohost address, label, build
    unsigned tohost = strtoul(argv[2], nullptr, 16), rep[3] = {0, 0, 0};
    Vcore_pipe d;
    d.cfg_bp_mode = 2;                          // gshare branch prediction
    d.rst_n = 0;
    for (int i = 0; i < 4; i++) { d.clk = 0; d.eval(); d.clk = 1; d.eval(); }
    d.rst_n = 1;
    for (long c = 0; c < 20000000; c++) {
        d.clk = 0; d.eval();
        if (d.dbg_dmem_we && d.dbg_dmem_addr >> 28 == 5) rep[(d.dbg_dmem_addr >> 2) % 4 % 3] = d.dbg_dmem_wdata;
        if (d.dbg_dmem_we && d.dbg_dmem_addr == tohost) {
            unsigned x = d.dbg_dmem_wdata;
            printf("SOC %s %s %s unpack=%u accel=%u software=%u code=%u\n", x == 1 ? "PASS" : "FAIL",
                   argv[3], argv[4], rep[0], rep[1], rep[2], x >> 1);
            return x != 1;
        }
        d.clk = 1; d.eval();
    }
    printf("SOC FAIL %s %s timeout\n", argv[3], argv[4]);
    return 1;
}
