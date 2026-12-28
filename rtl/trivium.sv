// Trivium keystream generator, 16 bits per cycle, used as the mask source.
//
// Seed it from a true random number generator in any real system: this block
// stretches entropy, it does not create any. ready rises 72 cycles after init.
module trivium (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        init,
    input  logic [79:0] key,              // key[0] is K1 of the specification
    input  logic [79:0] iv,
    output logic        ready,
    output logic [15:0] z                 // z[0] is the earliest keystream bit
);
  localparam int W = 16;
  logic [288:1] s;
  logic [6:0]   warm;
  logic [W-1:0] t1, t2, t3, n1, n2, n3;
  always_comb
    for (int i = 0; i < W; i++) begin
      t1[i] = s[66-i] ^ s[93-i];
      t2[i] = s[162-i] ^ s[177-i];
      t3[i] = s[243-i] ^ s[288-i];
      n1[i] = t1[i] ^ (s[91-i] & s[92-i]) ^ s[171-i];
      n2[i] = t2[i] ^ (s[175-i] & s[176-i]) ^ s[264-i];
      n3[i] = t3[i] ^ (s[286-i] & s[287-i]) ^ s[69-i];
    end
  assign z     = t1 ^ t2 ^ t3;
  assign ready = (warm == 0);

  // Step i of the W performed at once lands in position W-i of its register.
  logic [W:1] r1, r2, r3;
  always_comb
    for (int i = 0; i < W; i++) begin
      r1[W-i] = n3[i];
      r2[W-i] = n1[i];
      r3[W-i] = n2[i];
    end
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      s    <= '0;
      warm <= 7'd72;
    end else if (init) begin
      s    <= {3'b111, 112'd0, 80'(iv), 13'd0, 80'(key)};
      warm <= 7'd72;
    end else begin
      s    <= {s[288-W:178], r3, s[177-W:94], r2, s[93-W:1], r1};
      if (warm != 0) warm <= warm - 7'd1;
    end
  end
endmodule
