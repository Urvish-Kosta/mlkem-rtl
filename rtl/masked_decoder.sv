// First-order masked message decoding for one coefficient.
//
// Input:  arithmetic shares w0 + w1 = w (mod q), public v.
// Output: Boolean shares m0 ^ m1 = 1 when v - w lies in [833, 2496], which is
//         Compress_1 of FIPS 203.
//
// Method. With a = v - w0 - 833 and b = -w1, both reduced mod q, the bit is 1
// exactly when (a + b) mod q < 1664. As an integer S = a + b < 2q, so
//
//     bit = [S < 1664] ^ [S < 3329] ^ [S < 4993].
//
// Each comparison is the sign of a + (b - T), found with a bit-serial carry
// chain using one domain-oriented masked AND per bit:
//
//     carry' = a ^ ((a ^ b) & (a ^ carry)).
//
// a is known to domain 0 only and b to domain 1 only. Both are re-shared with
// fresh random bits before they first meet in logic. Each bit takes two cycles:
//
//   phase 0  re-share bit i of a and b;  compress the previous AND into carry
//   phase 1  evaluate the masked AND into registers
//
// The separate carry register is needed: it stops the terms of the masked AND
// from being visible next to the random bits that hide them.
module masked_decoder #(
    parameter bit RESHARE = 1'b1          // 0 removes the re-sharing (leaks)
) (
    input  logic        clk,
    input  logic        ld_w0,            // capture v - w0
    input  logic        ld_a,             // one cycle later: a into the shifter
    input  logic        ld_w1,            // capture b = -w1
    input  logic        run,
    input  logic        phase,
    input  logic [3:0]  bit_idx,          // 0..13
    input  logic [6:0]  rnd,              // fresh every cycle while run is high
    input  logic [11:0] v,
    input  logic [11:0] w0,
    input  logic [11:0] w1,
    output logic        m0,               // valid the cycle after bit 13, phase 1
    output logic        m1
);
  localparam logic [12:0] Q = 13'd3329;

  function automatic logic [11:0] sub_q(input logic [11:0] x, input logic [11:0] y);
    logic [12:0] d, r;
    d = {1'b0, x} - {1'b0, y};
    r = d + Q;
    sub_q = d[12] ? r[11:0] : d[11:0];
  endfunction

  // ---- Domain 0: a ---------------------------------------------------------
  logic [11:0] diff, a_sh;
  always_ff @(posedge clk) begin
    if (ld_w0)              diff <= sub_q(v, w0);
    else                    diff <= '0;
    if (ld_a)               a_sh <= sub_q(diff, 12'd833);
    else if (run && !phase) a_sh <= {1'b0, a_sh[11:1]};
  end

  // ---- Domain 1: b - T, subtracted serially --------------------------------
  logic [11:0] b_sh;
  logic [2:0]  borrow, t_bit, b_bit, borrow_n;
  always_comb begin
    t_bit[0] = (bit_idx == 4'd7) || (bit_idx == 4'd9) || (bit_idx == 4'd10);   // 1664
    t_bit[1] = (bit_idx == 4'd0) || (bit_idx == 4'd8) || (bit_idx == 4'd10)
            || (bit_idx == 4'd11);                                             // 3329
    t_bit[2] = (bit_idx == 4'd0) || (bit_idx == 4'd7) || (bit_idx == 4'd8)
            || (bit_idx == 4'd9) || (bit_idx == 4'd12);                        // 4993
    b_bit    = {3{b_sh[0]}} ^ t_bit ^ borrow;
    borrow_n = (~{3{b_sh[0]}} & (t_bit | borrow)) | (t_bit & borrow);
  end
  always_ff @(posedge clk) begin
    if (ld_w1) begin
      b_sh   <= sub_q(12'd0, w1);
      borrow <= '0;
    end else if (run && !phase) begin
      b_sh   <= {1'b0, b_sh[11:1]};
      borrow <= borrow_n;
    end
  end

  // ---- Masked carry chains, one per threshold ------------------------------
  logic       a0, a1;                    // Boolean shares of bit i of a
  logic [2:0] b0, b1;                    // Boolean shares of bit i of b - T
  logic [2:0] c0, c1;                    // carry into bit i
  logic [2:0] in0, cr0, in1, cr1;        // masked AND: inner and cross terms
  logic       ad0, ad1;                  // a, aligned with the AND output
  logic [2:0] p0, p1, q0, q1;
  logic       ra;
  logic [2:0] rb, rz;
  assign ra = RESHARE & rnd[0];
  assign rb = {3{RESHARE}} & rnd[3:1];
  assign rz = rnd[6:4];
  assign p0 = {3{a0}} ^ b0;
  assign p1 = {3{a1}} ^ b1;
  assign q0 = {3{a0}} ^ c0;
  assign q1 = {3{a1}} ^ c1;

  // None of these registers may hold its value. A hold path would feed cr0 back
  // into its own input logic, where the old masked product, its operands and the
  // next carry share are all visible at once; together they reveal the mask. So
  // each register either takes a new value or is cleared, every cycle.
  logic load;
  assign load = run && !phase;
  always_ff @(posedge clk) begin
    a0  <= load & (a_sh[0] ^ ra);
    a1  <= load & ra;
    b0  <= {3{load}} & rb;
    b1  <= {3{load}} & (b_bit ^ rb);
    c0  <= {3{load && bit_idx != 0}} & ({3{ad0}} ^ in0 ^ cr0);
    c1  <= {3{load && bit_idx != 0}} & ({3{ad1}} ^ in1 ^ cr1);
    in0 <= p0 & q0;
    cr0 <= (p0 & q1) ^ rz;
    in1 <= p1 & q1;
    cr1 <= (p1 & q0) ^ rz;
    ad0 <= a0;
    ad1 <= a1;
    // After bit 13 these are the sign bits (a has none, so b ^ carry). They are
    // valid for one cycle after the last phase and meaningless at other times.
    m0  <= ^(b0 ^ c0);
    m1  <= ^(b1 ^ c1);
  end
endmodule
