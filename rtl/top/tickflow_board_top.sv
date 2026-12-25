`timescale 1ns / 1ps

// AX7103B. The ROM contents select the replay scenario at build time.
module tickflow_board_top #(
    parameter int unsigned QUIET_BITS = 19,
    parameter bit USE_REPLAY = 1'b1
) (
    input logic sys_clk_p,
    input logic sys_clk_n,
    input logic rst_n
);
  logic clk_50m, clk_locked, core_rst_n;
  logic [7:0] rx_data;
  logic rx_valid, rx_ready, rx_last, first_fire, sent;
  logic bbo_valid, book_valid, stable;
  logic bid_valid, ask_valid;
  logic [31:0] bid_price, ask_price;
  logic [38:0] bid_share, ask_share;
  logic pkg_lost, framing_error, decode_error;

  // The Wizard includes IBUFDS, the MMCM and the output clock buffer.
  clk_wiz_0 u_clock (
      .clk_in1_p(sys_clk_p),
      .clk_in1_n(sys_clk_n),
      .clk_out1 (clk_50m),
      .locked   (clk_locked)
  );

  // A button press resets the test without stopping the ILA clock.
  reset_synchronizer u_reset (
      .clk        (clk_50m),
      .async_rst_n(rst_n && clk_locked),
      .rst_n      (core_rst_n)
  );

  if (USE_REPLAY) begin : g_replay
    packet_replay #(.QUIET_BITS(QUIET_BITS)) u_packet (
        .clk(clk_50m), .rst_n(core_rst_n),
        .m_tdata(rx_data), .m_tvalid(rx_valid), .m_tready(rx_ready),
        .m_tlast(rx_last), .first_fire(first_fire), .sent(sent)
    );
  end else begin : g_single
    packet_generator #(.QUIET_BITS(QUIET_BITS)) u_packet (
        .clk(clk_50m), .rst_n(core_rst_n),
        .m_tdata(rx_data), .m_tvalid(rx_valid), .m_tready(rx_ready),
        .m_tlast(rx_last), .first_fire(first_fire), .sent(sent)
    );
  end

  tickflow_top #(
      .TARGET_PORT(16'd12345),
      .TARGET_STOCK_LOCATE(16'd1)
  ) u_core (
      .clk            (clk_50m),
      .rst_n          (core_rst_n),
      .s_tdata        (rx_data),
      .s_tlast        (rx_last),
      .s_tvalid       (rx_valid),
      .s_tready       (rx_ready),
      .m_tvalid       (bbo_valid),
      .m_tready       (1'b1),
      .m_bid_valid    (bid_valid),
      .m_bid_price    (bid_price),
      .m_bid_share    (bid_share),
      .m_ask_valid    (ask_valid),
      .m_ask_price    (ask_price),
      .m_ask_share    (ask_share),
      .m_status_stable(stable),
      .pkg_lost       (pkg_lost),
      .book_valid     (book_valid),
      .framing_error  (framing_error),
      .decode_error   (decode_error)
  );

  // Arm on probe0 == 1 before pressing and releasing RESET_N.
  (* DONT_TOUCH = "TRUE" *) ila_bbo u_ila (
      .clk    (clk_50m),
      .probe0 (first_fire),
      .probe1 (rx_valid),
      .probe2 (rx_ready),
      .probe3 (rx_data),
      .probe4 (rx_last),
      .probe5 (bbo_valid),
      .probe6 (book_valid),
      .probe7 (bid_valid),
      .probe8 (bid_price),
      .probe9 (bid_share),
      .probe10(ask_valid),
      .probe11(ask_price),
      .probe12(ask_share),
      .probe13({pkg_lost, framing_error, decode_error}),
      .probe14(stable),
      .probe15(core_rst_n),
      .probe16(sent)
  );
endmodule
