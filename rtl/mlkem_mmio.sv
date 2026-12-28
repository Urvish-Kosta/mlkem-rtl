// Memory-mapped wrapper: poly_core plus its mask generator behind a 32-bit bus
// with single-cycle writes and combinational reads.
//
//   0x00 W  CTRL     [1:0] op  [6:4] slot  [8] share  [9] first; starts the core
//   0x00 R  STATUS   [0] busy  [1] mask generator ready  [2] built with masking
//   0x04 W  ADDR     [6:0] pair  [10:8] slot; also fetches that pair for DATA
//   0x08 W  DATA     [11:0] even, [27:16] odd coefficient; pair advances by one
//   0x08 R  DATA     the pair selected by the last ADDR write
//   0x0C W  SEED     five writes load a 160-bit seed and restart the generator
//   0x10 W  MSGSEL   [2:0] word  [3] share
//   0x10 R  MSG      the selected message word
//
// Only word writes are supported, and all but STATUS need the core to be idle.
// DECODE is ignored until the mask generator is ready. Seed it from a true
// random source in a real system.
module mlkem_mmio #(
    parameter bit MASKED = 1'b1
) (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        we,
    input  logic [4:0]  addr,
    input  logic [31:0] wdata,
    output logic [31:0] rdata
);
  localparam logic [2:0] R_CTRL = 3'd0, R_ADDR = 3'd1, R_DATA = 3'd2, R_SEED = 3'd3, R_MSG = 3'd4;
  logic [2:0] r;
  assign r = addr[4:2];

  logic         start, busy, ready, h_we, h_re, m_re, fresh_h, fresh_m;
  logic [2:0]   slot_q, h_slot;
  logic [6:0]   pair_q, h_pair;
  logic [23:0]  h_rdata, h_hold;
  logic [31:0]  m_rdata, m_hold;
  logic [13:0]  rnd;

  assign start  = we && r == R_CTRL && (ready || wdata[1:0] != 2'd3);
  assign h_re   = we && r == R_ADDR;
  assign h_we   = we && r == R_DATA;
  assign m_re   = we && r == R_MSG;
  assign h_slot = h_re ? wdata[10:8] : slot_q;
  assign h_pair = h_re ? wdata[6:0]  : pair_q;

  // The core shows read data for one cycle only, so keep a copy for the bus.
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      slot_q  <= '0;
      pair_q  <= '0;
      h_hold  <= '0;
      m_hold  <= '0;
      fresh_h <= 1'b0;
      fresh_m <= 1'b0;
    end else begin
      fresh_h <= h_re;
      fresh_m <= m_re;
      if (h_re) {slot_q, pair_q} <= {wdata[10:8], wdata[6:0]};
      if (h_we) pair_q <= pair_q + 7'd1;
      if (fresh_h) h_hold <= h_rdata;
      if (fresh_m) m_hold <= m_rdata;
    end
  end

  logic [23:0] h_out;
  assign h_out = fresh_h ? h_rdata : h_hold;
  always_comb
    case (r)
      R_CTRL:  rdata = {29'd0, MASKED, ready, busy};
      R_DATA:  rdata = {4'd0, h_out[23:12], 4'd0, h_out[11:0]};
      R_MSG:   rdata = fresh_m ? m_rdata : m_hold;
      default: rdata = '0;
    endcase

  poly_core #(.MASKED(MASKED), .WIPE(MASKED)) u_core (
      .clk, .rst_n, .start, .op(wdata[1:0]), .slot(wdata[6:4]), .share(wdata[8]),
      .first(wdata[9]), .busy, .done(), .host_we(h_we), .host_re(h_re), .host_slot(h_slot),
      .host_pair(h_pair), .host_wdata({wdata[27:16], wdata[11:0]}), .host_rdata(h_rdata),
      .msg_re(m_re), .msg_share(wdata[3]), .msg_word(wdata[2:0]), .msg_rdata(m_rdata), .rnd);

  if (MASKED) begin : g_rng
    logic [159:0] seed;
    logic [2:0]   n;
    logic         init, seeded, gen_ready;
    logic [15:0]  z;
    always_ff @(posedge clk or negedge rst_n) begin
      if (!rst_n) begin
        seed   <= '0;
        n      <= '0;
        init   <= 1'b0;
        seeded <= 1'b0;
      end else begin
        init <= 1'b0;
        if (we && r == R_SEED) begin
          seed <= {seed[127:0], wdata};
          n    <= (n == 3'd4) ? 3'd0 : n + 3'd1;
          init <= (n == 3'd4);
          if (n != 3'd4) seeded <= 1'b0;
        end
        if (init) seeded <= 1'b1;
      end
    end
    trivium u_rng (.clk, .rst_n, .init, .key(seed[79:0]), .iv(seed[159:80]), .ready(gen_ready), .z);
    assign rnd   = z[13:0];
    assign ready = seeded && gen_ready;
  end else begin : g_rng
    assign rnd   = '0;
    assign ready = 1'b1;
  end
endmodule
