`timescale 1ns / 1ps
// Simulation-only replacements for the two Vivado IPs. The testbench
// drives core-clock edges directly and can take the clock model out of lock.
/* verilator lint_off DECLFILENAME */
module clk_wiz_0 (
    input logic clk_in1_p, clk_in1_n,
    output logic clk_out1, locked
);
  assign clk_out1 = clk_in1_p;
  assign locked = clk_in1_p ^ clk_in1_n;
endmodule

module ila_bbo (
    input logic clk,
    input logic probe0, probe1, probe2,
    input logic [7:0] probe3,
    input logic probe4, probe5, probe6, probe7,
    input logic [31:0] probe8,
    input logic [38:0] probe9,
    input logic probe10,
    input logic [31:0] probe11,
    input logic [38:0] probe12,
    input logic [2:0] probe13,
    input logic probe14, probe15, probe16
);
endmodule
/* verilator lint_on DECLFILENAME */

module board_sim #(parameter int unsigned REPLAY = 0) (
    input  logic clk, rst_n, locked, ready,
    output logic reset_done, first_fire, valid, rx_ready, last, sent,
    output logic [7:0] data,
    output logic bbo, trusted, bid, ask, stable,
    output logic [31:0] price,
    output logic [38:0] shares,
    output logic [31:0] ask_price,
    output logic [38:0] ask_shares,
    output logic ila_clk,
    output logic [2:0] errors,
    output logic tx_valid, tx_first, tx_last, tx_sent,
    output logic [7:0] tx_data
);
  tickflow_board_top #(.QUIET_BITS(3), .USE_REPLAY(REPLAY != 0)) board (
      .sys_clk_p(clk), .sys_clk_n(clk ^ locked), .rst_n(rst_n)
  );

  // Observe the actual probe connections, including the ILA trigger.
  assign ila_clk    = board.u_ila.clk;
  assign first_fire = board.u_ila.probe0;
  assign valid      = board.u_ila.probe1;
  assign rx_ready   = board.u_ila.probe2;
  assign data       = board.u_ila.probe3;
  assign last       = board.u_ila.probe4;
  assign bbo        = board.u_ila.probe5;
  assign trusted    = board.u_ila.probe6;
  assign bid        = board.u_ila.probe7;
  assign price      = board.u_ila.probe8;
  assign shares     = board.u_ila.probe9;
  assign ask        = board.u_ila.probe10;
  assign ask_price  = board.u_ila.probe11;
  assign ask_shares = board.u_ila.probe12;
  assign errors     = board.u_ila.probe13;
  assign stable     = board.u_ila.probe14;
  assign reset_done = board.u_ila.probe15;
  assign sent       = board.u_ila.probe16;

  // An independent copy lets the test hold TLAST even if the core is ready.
  if (REPLAY != 0) begin : g_replay
    packet_replay #(.QUIET_BITS(3)) tx (
        .clk(clk), .rst_n(reset_done), .m_tready(ready), .m_tdata(tx_data),
        .m_tvalid(tx_valid), .m_tlast(tx_last), .first_fire(tx_first), .sent(tx_sent)
    );
  end else begin : g_single
    packet_generator #(.QUIET_BITS(3)) tx (
        .clk(clk), .rst_n(reset_done), .m_tready(ready), .m_tdata(tx_data),
        .m_tvalid(tx_valid), .m_tlast(tx_last), .first_fire(tx_first), .sent(tx_sent)
    );
  end
endmodule
