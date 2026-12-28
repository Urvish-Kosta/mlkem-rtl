// Drop-in replacement for the data memory of riscv-rv32im-core.
//
// The core instantiates a module called dmem with exactly these ports. Compiling
// this file instead of the original adds the accelerator at 0x40000000 without
// changing the core. The RAM behaviour is the same as upstream.
module dmem import riscv_pkg::*; #(
    parameter int unsigned WORDS = 16384          // 64 KiB
) (
    input  logic            clk,
    input  logic [XLEN-1:0] addr,
    input  logic            we,
    input  logic [1:0]      size,                 // 0 byte, 1 half, 2 word
    input  logic [XLEN-1:0] wdata,
    output logic [XLEN-1:0] rword
);
`ifdef UNMASKED
  localparam bit MASKED = 1'b0;
`else
  localparam bit MASKED = 1'b1;
`endif
  logic [31:0] mem [WORDS];
  string       hexfile;
  initial begin
    for (int i = 0; i < WORDS; i++) mem[i] = 32'h0;
    if ($value$plusargs("hex=%s", hexfile)) $readmemh(hexfile, mem);
  end

  logic [XLEN-1:0]          off;
  logic [$clog2(WORDS)-1:0] idx;
  logic                     is_dev;
  logic [31:0]              dev_rdata;
  assign off    = addr - RESET_PC;
  assign idx    = off[$clog2(WORDS)+1:2];
  assign is_dev = (addr[31:28] == 4'h4);
  assign rword  = is_dev ? dev_rdata : mem[idx];

  always_ff @(posedge clk)
    if (we && !is_dev)
      case (size)
        2'b00:   mem[idx][{addr[1:0], 3'b000} +: 8] <= wdata[7:0];
        2'b01:   mem[idx][{addr[1], 4'b0000} +: 16] <= wdata[15:0];
        default: mem[idx] <= wdata;
      endcase

  // The upstream port has no reset, so hold the device in reset for 8 cycles.
  logic [3:0] por = '0;
  always_ff @(posedge clk) if (!por[3]) por <= por + 4'd1;

  mlkem_mmio #(.MASKED(MASKED)) u_mlkem (
      .clk, .rst_n(por[3]), .we(we && is_dev && size == 2'b10), .addr(addr[4:0]),
      .wdata, .rdata(dev_rdata));
endmodule
