// One polynomial: 256 coefficients in two banks.
//
// Coefficient j lives in bank ^j (address parity) at row j[7:1]. Two indices
// that differ in exactly one bit always have opposite parity, so both operands
// of any butterfly, and both halves of any coefficient pair, can be accessed in
// the same cycle without conflicts. Ports x and y must therefore differ in
// exactly one address bit whenever both are in use.
module poly_ram #(
    parameter bit WIPE = 1'b1
) (
    input  logic        clk,
    input  logic        re,
    input  logic [7:0]  raddr_x,
    input  logic [7:0]  raddr_y,
    output logic [11:0] rdata_x,
    output logic [11:0] rdata_y,
    input  logic        we_x,
    input  logic        we_y,
    input  logic [7:0]  waddr_x,
    input  logic [7:0]  waddr_y,
    input  logic [11:0] wdata_x,
    input  logic [11:0] wdata_y
);
  logic        rx_bank, wx_bank, wy_bank, sel;
  logic [11:0] q0, q1;
  logic        sx0, sx1;
  assign rx_bank = ^raddr_x;
  assign wx_bank = ^waddr_x;
  assign wy_bank = ^waddr_y;
  assign sx0     = we_x & ~wx_bank;       // port x writes bank 0
  assign sx1     = we_x &  wx_bank;       // port x writes bank 1

  ram_bank #(.WIPE(WIPE)) u_bank0 (
      .clk, .re, .raddr(rx_bank ? raddr_y[7:1] : raddr_x[7:1]), .rdata(q0),
      .we(sx0 | (we_y & ~wy_bank)), .waddr(sx0 ? waddr_x[7:1] : waddr_y[7:1]),
      .wdata(sx0 ? wdata_x : wdata_y));
  ram_bank #(.WIPE(WIPE)) u_bank1 (
      .clk, .re, .raddr(rx_bank ? raddr_x[7:1] : raddr_y[7:1]), .rdata(q1),
      .we(sx1 | (we_y & wy_bank)), .waddr(sx1 ? waddr_x[7:1] : waddr_y[7:1]),
      .wdata(sx1 ? wdata_x : wdata_y));

  always_ff @(posedge clk) sel <= rx_bank;
  assign rdata_x = sel ? q1 : q0;
  assign rdata_y = sel ? q0 : q1;

`ifndef SYNTHESIS
  always_ff @(posedge clk)
    if (we_x && we_y && wx_bank == wy_bank) $fatal(1, "poly_ram: write bank conflict");
`endif
endmodule
