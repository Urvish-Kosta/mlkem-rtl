// 128 x 12-bit memory, one write port and one registered read port.
//
// With WIPE = 1 the read register returns to zero whenever re is low, so a value
// is visible to downstream logic for exactly the cycle in which it was asked for.
// With WIPE = 0 the bank reads every cycle, which is the usual coding style and
// serves as the unprotected comparison for the leakage experiments.
module ram_bank #(
    parameter bit WIPE = 1'b1
) (
    input  logic        clk,
    input  logic        re,
    input  logic [6:0]  raddr,
    output logic [11:0] rdata,
    input  logic        we,
    input  logic [6:0]  waddr,
    input  logic [11:0] wdata
);
  logic [11:0] mem [0:127];
  always_ff @(posedge clk) if (we) mem[waddr] <= wdata;
  always_ff @(posedge clk) begin
    if (WIPE && !re) rdata <= '0;
    else             rdata <= mem[raddr];
  end
endmodule
