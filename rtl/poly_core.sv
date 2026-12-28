// ML-KEM polynomial core: everything K-PKE.Decrypt does to the secret key.
//
//   m = Compress_1( v - NTT^-1( sum_i s_i o NTT(u_i) ) )
//
// Five polynomial slots share one butterfly:
//   0 S0   1 S1   secret key, two arithmetic shares, NTT domain
//   2 U           public operand (u_i, later v)
//   3 W0   4 W1   accumulators, two shares
//
//   op 0  NTT     slot <- NTT(slot)
//   op 1  INTT    slot <- NTT^-1(slot), scaling included
//   op 2  MAC     W[share] <- (first ? 0 : W[share]) + S[share] o U
//   op 3  DECODE  message shares <- decode(U - W0 - W1)
//
// Pulse start for one cycle while busy is low; done pulses as busy falls. The
// host port is legal only while idle. Latency depends only on op.
//
// Side-channel rules (MASKED = 1, WIPE = 1), checked by "make leakage":
//   * linear operations handle one share at a time;
//   * a memory slot drives its outputs only in the cycle it is read;
//   * every operand register is zero again before done, so an operation on
//     share 1 never overlaps or overwrites a remnant of share 0;
//   * the only logic that combines shares is masked_decoder.
// The host must do its part: leave at least one idle cycle between transfers of
// share 0 and share 1, for both coefficients and message words.
//
// MASKED = 0 keeps slots 0, 2 and 3 only and decodes in the clear. Use it with
// WIPE = 0 for the unprotected baseline.
module poly_core #(
    parameter bit MASKED  = 1'b1,
    parameter bit WIPE    = 1'b1,
    parameter bit RESHARE = 1'b1
) (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        start,
    input  logic [1:0]  op,
    input  logic [2:0]  slot,
    input  logic        share,
    input  logic        first,
    output logic        busy,
    output logic        done,
    // Host access to coefficient pair {2p+1, 2p}
    input  logic        host_we,
    input  logic        host_re,
    input  logic [2:0]  host_slot,
    input  logic [6:0]  host_pair,
    input  logic [23:0] host_wdata,
    output logic [23:0] host_rdata,       // one cycle after host_re
    // Message shares, 32 bits at a time
    input  logic        msg_re,
    input  logic        msg_share,
    input  logic [2:0]  msg_word,
    output logic [31:0] msg_rdata,        // one cycle after msg_re
    input  logic [13:0] rnd               // fresh randomness every cycle
);
  localparam logic [1:0] OP_INTT = 2'd1, OP_MAC = 2'd2, OP_DEC = 2'd3;
  localparam logic [2:0] S0 = 3'd0, S1 = 3'd1, U = 3'd2, W0 = 3'd3, W1 = 3'd4;
  localparam int LAT = 5;                 // butterfly latency
  localparam logic [2:0] DRAIN = 3'd6;    // RAM read + butterfly + write-back

  typedef enum logic [2:0] {S_IDLE, S_RUN, S_DRAIN, S_MAC, S_DEC} state_t;
  state_t state;

  logic [1:0] op_q;
  logic [2:0] slot_q;
  logic       share_q, first_q;
  logic [2:0] layer;                      // 0..6 in execution order
  logic [6:0] k;                          // butterfly number within the layer
  logic [2:0] drain;
  logic [7:0] pair;                       // coefficient pair, 128 = tail
  logic [2:0] phase;                      // MAC slot, 0..4
  logic       dec_done;
  logic       start_mac;
  assign start_mac = (state == S_IDLE) && start && (op == OP_MAC);

  // ---- Butterfly addressing ------------------------------------------------
  // s = log2(len). The operands are j (bit s clear) and j + len (bit s set).
  logic [2:0] s;
  logic [7:0] low_mask, j_a, j_b, group;
  logic [6:0] zidx;
  assign s        = (op_q == OP_INTT) ? layer + 3'd1 : 3'd7 - layer;
  assign low_mask = (8'd1 << s) - 8'd1;
  assign j_a      = ({k, 1'b0} & ~((low_mask << 1) | 8'd1)) | ({1'b0, k} & low_mask);
  assign j_b      = j_a | (8'd1 << s);
  assign group    = {1'b0, k} >> s;
  assign zidx     = (op_q == OP_INTT) ? 7'((8'd1 << (4'd8 - {1'b0, s})) - 8'd1 - group)
                                      : 7'((8'd1 << (3'd7 - s)) + group);

  // ---- Multiply-accumulate -------------------------------------------------
  // Five operations per coefficient pair, issued back to back. Seeding t1 and t2
  // with the old accumulator makes accumulation free.
  //   phase 0  t0 = a1*b1          phase 3  c0 = t2 + t0*gamma  (previous pair)
  //   phase 1  t1 = w1 + a0*b1     phase 4  c1 = t1 + a1*b0     (previous pair)
  //   phase 2  t2 = w0 + a0*b0
  // The dependent operations wait one slot, which hides the pipeline latency.
  logic [11:0] a0, a1, b0, b1, w0, w1, a1_prev, b0_prev, t0, t1, t2;
  logic [6:0]  prev_pair;
  logic [11:0] zeta, gamma;
  assign prev_pair = pair[6:0] - 7'd1;
  // gamma(2i) = zeta(64+i), gamma(2i+1) = -zeta(64+i); zeta is never zero
  assign gamma = prev_pair[0] ? 12'd3329 - zeta : zeta;
  zeta_rom u_rom (.clk, .idx((state == S_MAC) ? {1'b1, prev_pair[6:1]} : zidx), .zeta);

  // ---- Memories ------------------------------------------------------------
  logic [7:0]  rx, ry, wx_addr, wy_addr;
  logic [4:0]  re, wx_en, wy_en;
  logic [11:0] wx_data, wy_data;
  logic [11:0] qx [0:4];
  logic [11:0] qy [0:4];
  logic        dec_re0, dec_re1;
  logic [6:0]  dec_pair;
  for (genvar g = 0; g < 5; g++) begin : g_slot
    if (MASKED || g == 0 || g == 2 || g == 3) begin : g_on
      poly_ram #(.WIPE(WIPE)) u_ram (
          .clk, .re(re[g]), .raddr_x(rx), .raddr_y(ry), .rdata_x(qx[g]), .rdata_y(qy[g]),
          .we_x(wx_en[g]), .we_y(wy_en[g]), .waddr_x(wx_addr), .waddr_y(wy_addr),
          .wdata_x(wx_data), .wdata_y(wy_data));
    end else begin : g_off
      assign qx[g] = '0;
      assign qy[g] = '0;
    end
  end

  logic [2:0]  rslot;                     // slot on the shared read path
  logic [2:0]  host_slot_q;
  logic        mac_share;
  logic [11:0] rd_x, rd_y, acc_x, acc_y;
  assign mac_share = (state == S_IDLE) ? share : share_q;
  assign rslot = (state == S_MAC)  ? (share_q ? S1 : S0) :
                 (state == S_IDLE) ? host_slot_q : slot_q;
  always_comb begin
    rd_x = '0;
    rd_y = '0;
    for (int i = 0; i < 5; i++)
      if (rslot == 3'(i)) begin
        rd_x = qx[i];
        rd_y = qy[i];
      end
  end
  assign acc_x = share_q ? qx[W1] : qx[W0];
  assign acc_y = share_q ? qy[W1] : qy[W0];
  assign host_rdata = {rd_y, rd_x};

  logic mac_re, mac_first;
  logic [6:0] mac_pair;
  assign mac_re    = start_mac || (state == S_MAC && phase == 3'd4 && pair < 8'd127);
  assign mac_first = start_mac ? first : first_q;
  assign mac_pair  = start_mac ? 7'd0 : (phase == 3'd4) ? pair[6:0] + 7'd1 : pair[6:0];
  always_comb begin
    re = '0;
    rx = {host_pair, 1'b0};
    ry = {host_pair, 1'b1};
    if (start_mac || state == S_MAC) begin
      re[mac_share ? S1 : S0] = mac_re;
      re[U]                   = mac_re;
      re[mac_share ? W1 : W0] = mac_re && !mac_first;
      rx = {mac_pair, 1'b0};
      ry = {mac_pair, 1'b1};
    end else if (state == S_RUN) begin
      for (int i = 0; i < 5; i++) re[i] = (slot_q == 3'(i));
      rx = j_a;
      ry = j_b;
    end else if (state == S_DEC) begin
      re[U]  = dec_re0;
      re[W0] = dec_re0;
      re[W1] = dec_re1;
      rx = {dec_pair, 1'b0};
      ry = {dec_pair, 1'b1};
    end else if (state == S_IDLE) begin
      for (int i = 0; i < 5; i++) re[i] = host_re && (host_slot == 3'(i));
    end
  end

  // ---- Shared butterfly ----------------------------------------------------
  logic        bf_inv;
  logic [11:0] bf_a, bf_b, bf_z, bf_u, bf_v;
  always_comb begin
    bf_inv = (state != S_MAC) && (op_q == OP_INTT);
    bf_a   = rd_x;
    bf_b   = rd_y;
    bf_z   = zeta;
    if (state == S_MAC) begin
      case (phase)
        3'd0:    begin bf_a = '0; bf_b = rd_y;    bf_z = qy[U];   end
        3'd1:    begin bf_a = w1; bf_b = a0;      bf_z = b1;      end
        3'd2:    begin bf_a = w0; bf_b = a0;      bf_z = b0;      end
        3'd3:    begin bf_a = t2; bf_b = t0;      bf_z = gamma;   end
        default: begin bf_a = t1; bf_b = a1_prev; bf_z = b0_prev; end
      endcase
    end
  end
  butterfly u_bf (.clk, .inverse(bf_inv), .a(bf_a), .b(bf_b), .z(bf_z), .u(bf_u), .v(bf_v));

  always_ff @(posedge clk) begin
    if (state == S_MAC) begin
      if (phase == 3'd0) begin
        a1_prev <= a1;    b0_prev <= b0;
        a0 <= rd_x;       a1 <= rd_y;
        b0 <= qx[U];      b1 <= qy[U];
        w0 <= first_q ? '0 : acc_x;
        w1 <= first_q ? '0 : acc_y;
        t0 <= bf_u;
      end
      if (phase == 3'd1) t1 <= bf_u;
      if (phase == 3'd2) t2 <= bf_u;
    end else if (WIPE) begin
      {a0, a1, b0, b1, w0, w1, a1_prev, b0_prev, t0, t1, t2} <= '0;
    end
  end

  // ---- Write-back: addresses travel alongside the data ---------------------
  logic           rd_valid, push_x, push_y;
  logic [7:0]     ja_q, jb_q, push_xa, push_ya;
  logic [LAT-1:0] wx_sr, wy_sr;
  logic [7:0]     xa_sr [0:LAT-1];
  logic [7:0]     ya_sr [0:LAT-1];
  always_comb begin
    push_x  = rd_valid;
    push_y  = rd_valid;
    push_xa = ja_q;
    push_ya = jb_q;
    if (state == S_MAC) begin
      push_x  = (phase == 3'd3) && (pair != 0);
      push_y  = (phase == 3'd4) && (pair != 0);
      push_xa = {prev_pair, 1'b0};
      push_ya = {prev_pair, 1'b1};
    end
  end
  always_ff @(posedge clk) begin
    xa_sr[0] <= push_xa;
    ya_sr[0] <= push_ya;
    for (int i = 1; i < LAT; i++) begin
      xa_sr[i] <= xa_sr[i-1];
      ya_sr[i] <= ya_sr[i-1];
    end
    ja_q <= j_a;
    jb_q <= j_b;
  end
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      wx_sr       <= '0;
      wy_sr       <= '0;
      rd_valid    <= 1'b0;
      host_slot_q <= '0;
    end else begin
      wx_sr       <= {wx_sr[LAT-2:0], push_x};
      wy_sr       <= {wy_sr[LAT-2:0], push_y};
      rd_valid    <= (state == S_RUN);
      host_slot_q <= host_slot;
    end
  end

  logic [2:0] wslot;
  logic       idle;
  assign idle    = (state == S_IDLE);
  assign wslot   = idle ? host_slot : (op_q == OP_MAC) ? (share_q ? W1 : W0) : slot_q;
  assign wx_addr = idle ? {host_pair, 1'b0} : xa_sr[LAT-1];
  assign wy_addr = idle ? {host_pair, 1'b1} : ya_sr[LAT-1];
  assign wx_data = idle ? host_wdata[11:0]  : bf_u;
  // MAC results always leave on u; the transforms' second result is v.
  assign wy_data = idle ? host_wdata[23:12] : (op_q == OP_MAC) ? bf_u : bf_v;
  always_comb
    for (int i = 0; i < 5; i++) begin
      wx_en[i] = (wslot == 3'(i)) && (idle ? host_we : wx_sr[LAT-1]);
      wy_en[i] = (wslot == 3'(i)) && (idle ? host_we : wy_sr[LAT-1]);
    end

  // ---- Message decoding ----------------------------------------------------
  if (MASKED) begin : g_dec
    // 28 cycles per pair. The next pair is fetched during the last four, with an
    // empty cycle between the two shares so they never follow one another
    // through the shared read path.
    logic [4:0]   cnt;
    logic         live;                   // a pair is in the carry chains
    logic         ld_w0, ld_a, ld_w1, take;
    logic [1:0]   d0, d1;
    logic [255:0] m0, m1;
    logic [31:0]  r0, r1;
    logic         fetch;
    assign fetch    = (state == S_DEC) && (pair < 8'd128);
    assign dec_pair = pair[6:0];
    assign dec_re0  = fetch && (cnt == 5'd24);
    assign dec_re1  = fetch && (cnt == 5'd26);
    assign dec_done = (state == S_DEC) && take && !live;
    always_ff @(posedge clk or negedge rst_n) begin
      if (!rst_n) begin
        cnt  <= 5'd24;
        live <= 1'b0;
        {ld_w0, ld_a, ld_w1, take} <= '0;
      end else begin
        ld_w0 <= dec_re0;
        ld_a  <= ld_w0;
        ld_w1 <= dec_re1;
        take  <= live && (cnt == 5'd27);
        if (state != S_DEC) begin
          cnt  <= 5'd24;
          live <= 1'b0;
        end else begin
          cnt <= (cnt == 5'd27) ? 5'd0 : cnt + 5'd1;
          if (cnt == 5'd27) live <= ld_w1;
        end
      end
    end
    for (genvar g = 0; g < 2; g++) begin : g_lane
      masked_decoder #(.RESHARE(RESHARE)) u_dec (
          .clk, .ld_w0, .ld_a, .ld_w1, .run(live), .phase(cnt[0]), .bit_idx(cnt[4:1]),
          .rnd(rnd[7*g +: 7]), .v(g == 0 ? qx[U] : qy[U]),
          .w0(g == 0 ? qx[W0] : qy[W0]), .w1(g == 0 ? qx[W1] : qy[W1]),
          .m0(d0[g]), .m1(d1[g]));
    end
    always_ff @(posedge clk) begin
      if (take) begin
        m0 <= {d0, m0[255:2]};
        m1 <= {d1, m1[255:2]};
      end
      r0 <= (msg_re && !msg_share) ? m0[{msg_word, 5'd0} +: 32] : '0;
      r1 <= (msg_re &&  msg_share) ? m1[{msg_word, 5'd0} +: 32] : '0;
    end
    assign msg_rdata = r0 | r1;
  end else begin : g_dec
    // Unprotected: one pair per cycle.
    logic         v1, v2;
    logic [11:0]  dx, dy;
    logic [255:0] m;
    logic [31:0]  r;
    function automatic logic [11:0] sub_q(input logic [11:0] x, input logic [11:0] y);
      logic [12:0] d, e;
      d = {1'b0, x} - {1'b0, y};
      e = d + 13'd3329;
      sub_q = d[12] ? e[11:0] : d[11:0];
    endfunction
    assign dec_pair = pair[6:0];
    assign dec_re0  = (state == S_DEC) && (pair < 8'd128);
    assign dec_re1  = 1'b0;
    assign dec_done = (state == S_DEC) && (pair == 8'd128) && !v1 && !v2;
    always_ff @(posedge clk or negedge rst_n)
      if (!rst_n) {v2, v1} <= '0;
      else        {v2, v1} <= {v1, dec_re0};
    always_ff @(posedge clk) begin
      dx <= sub_q(qx[U], qx[W0]);
      dy <= sub_q(qy[U], qy[W0]);
      if (v2) m <= {dy >= 12'd833 && dy <= 12'd2496, dx >= 12'd833 && dx <= 12'd2496, m[255:2]};
      r <= (msg_re && !msg_share) ? m[{msg_word, 5'd0} +: 32] : '0;
    end
    assign msg_rdata = r;
    logic unused;
    assign unused = &{1'b0, rnd, RESHARE};
  end

  // ---- Sequencer -----------------------------------------------------------
  assign busy = !idle;
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      state   <= S_IDLE;
      op_q    <= '0;
      slot_q  <= '0;
      share_q <= 1'b0;
      first_q <= 1'b0;
      layer   <= '0;
      k       <= '0;
      drain   <= '0;
      pair    <= '0;
      phase   <= '0;
      done    <= 1'b0;
    end else begin
      done <= 1'b0;
      case (state)
        S_IDLE: if (start) begin
          op_q    <= op;
          slot_q  <= slot;
          share_q <= share & MASKED;
          first_q <= first;
          layer   <= '0;
          k       <= '0;
          pair    <= '0;
          phase   <= '0;
          state   <= (op == OP_MAC) ? S_MAC : (op == OP_DEC) ? S_DEC : S_RUN;
        end
        S_RUN: begin
          k <= k + 7'd1;
          if (k == 7'd127) begin
            drain <= DRAIN - 3'd1;
            state <= S_DRAIN;
          end
        end
        S_DRAIN: begin
          drain <= drain - 3'd1;
          if (drain == 0) begin
            layer <= layer + 3'd1;
            if (op_q == OP_MAC || layer == 3'd6) begin
              state <= S_IDLE;
              done  <= 1'b1;
            end else state <= S_RUN;
          end
        end
        S_MAC: begin
          phase <= (phase == 3'd4) ? 3'd0 : phase + 3'd1;
          if (phase == 3'd4) begin
            pair <= pair + 8'd1;
            if (pair == 8'd128) begin
              drain <= DRAIN - 3'd1;
              state <= S_DRAIN;
            end
          end
        end
        S_DEC: begin
          if (MASKED ? dec_re1 : dec_re0) pair <= pair + 8'd1;
          if (dec_done) begin
            state <= S_IDLE;
            done  <= 1'b1;
          end
        end
        default: state <= S_IDLE;
      endcase
    end
  end
endmodule
