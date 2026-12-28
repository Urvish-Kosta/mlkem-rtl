// Unified butterfly for ML-KEM (q = 3329). Fully pipelined, latency 5.
//
//   inverse = 0 (Cooley-Tukey):   u = a + b*z         v = a - b*z
//   inverse = 1 (Gentleman-Sande): u = (a + b)/2      v = (b - a)*z/2
//
// Halving in every inverse layer gives 2^-7 = 128^-1 after seven layers, so the
// inverse transform needs no separate scaling pass. With inverse = 0, output u
// doubles as the multiply-accumulate used for base multiplication.
//
// There is no data-dependent control: every operand takes the same path.
module butterfly (
    input  logic        clk,
    input  logic        inverse,
    input  logic [11:0] a,
    input  logic [11:0] b,
    input  logic [11:0] z,
    output logic [11:0] u,
    output logic [11:0] v
);
  localparam logic [12:0] Q = 13'd3329;

  function automatic logic [11:0] add_q(input logic [11:0] x, input logic [11:0] y);
    logic [12:0] s, r;
    s = {1'b0, x} + {1'b0, y};
    r = s - Q;
    add_q = (s >= Q) ? r[11:0] : s[11:0];
  endfunction

  function automatic logic [11:0] sub_q(input logic [11:0] x, input logic [11:0] y);
    logic [12:0] d, r;
    d = {1'b0, x} - {1'b0, y};
    r = d + Q;
    sub_q = d[12] ? r[11:0] : d[11:0];
  endfunction

  // x/2 mod q: q is odd, so odd x becomes (x + q)/2.
  function automatic logic [11:0] half_q(input logic [11:0] x);
    logic [12:0] s;
    s = {1'b0, x} + (x[0] ? Q : 13'd0);
    half_q = s[12:1];
  endfunction

  logic        inv1, inv2, inv3, inv4;
  logic [11:0] a1, a2, a3, a4;
  logic [11:0] m1, z1;
  logic [23:0] p2;
  logic [12:0] p3;
  logic [11:0] t3;
  logic [11:0] r4;

  // Barrett reduction: t = floor(p * 5039 / 2^24) is floor(p/q) or one less for
  // every p < q^2, so p - t*q < 2q and one conditional subtraction finishes it.
  logic [36:0] barrett;
  logic [12:0] tq, rem, rem_sub;
  assign barrett = p2 * 37'd5039;
  // Only the low 13 bits matter; q = 2^11 + 2^10 + 2^8 + 1.
  assign tq      = {t3[1:0], 11'd0} + {t3[2:0], 10'd0} + {t3[4:0], 8'd0} + {1'b0, t3};
  assign rem     = p3 - tq;
  assign rem_sub = rem - Q;

  always_ff @(posedge clk) begin
    // 1: pre-add/sub
    inv1 <= inverse;
    a1   <= inverse ? add_q(a, b) : a;
    m1   <= inverse ? sub_q(b, a) : b;
    z1   <= z;
    // 2: multiply
    inv2 <= inv1;
    a2   <= a1;
    p2   <= m1 * z1;
    // 3: quotient estimate
    inv3 <= inv2;
    a3   <= a2;
    p3   <= p2[12:0];
    t3   <= barrett[35:24];
    // 4: remainder
    inv4 <= inv3;
    a4   <= a3;
    r4   <= (rem >= Q) ? rem_sub[11:0] : rem[11:0];
    // 5: post-add/sub or halving
    u    <= inv4 ? half_q(a4) : add_q(a4, r4);
    v    <= inv4 ? half_q(r4) : sub_q(a4, r4);
  end
endmodule
