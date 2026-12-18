`timescale 1ns / 1ps
module itch_pipeline (
    input logic clk,
    input logic rst_n,

    // UDP Payload Input
    input  logic [63:0] s_tdata,
    input  logic [ 7:0] s_tkeep,
    input  logic        s_tlast,
    input  logic        s_tvalid,
    output logic        s_tready,

    // Decoded Order Event
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic [ 7:0] m_msg_type,
    output logic [15:0] m_stock_locate,
    output logic [63:0] m_order_ref,
    output logic [63:0] m_new_order_ref,
    output logic        m_side,
    output logic [31:0] m_shares,
    output logic [31:0] m_price,

    // Sideband Telemetry
    output logic pkg_lost,
    output logic framing_error,
    output logic decode_error
);

  logic [63:0] itch_tdata;
  logic [ 7:0] itch_tkeep;
  logic        itch_tlast;
  logic        itch_tvalid;
  logic        itch_tready;
  logic        itch_abort;

  moldudp64_framer u_framer (
      .clk  (clk),
      .rst_n(rst_n),

      .s_tdata (s_tdata),
      .s_tkeep (s_tkeep),
      .s_tlast (s_tlast),
      .s_tvalid(s_tvalid),
      .s_tready(s_tready),

      .m_tdata (itch_tdata),
      .m_tkeep (itch_tkeep),
      .m_tlast (itch_tlast),
      .m_tvalid(itch_tvalid),
      .m_tready(itch_tready),

      .m_abort (itch_abort),
      .pkg_lost(pkg_lost),
      .framing_error(framing_error)
  );

  itch_decoder u_decoder (
      .clk  (clk),
      .rst_n(rst_n),

      .s_tdata (itch_tdata),
      .s_tkeep (itch_tkeep),
      .s_tlast (itch_tlast),
      .s_tvalid(itch_tvalid),
      .s_tready(itch_tready),
      .s_abort (itch_abort),

      .m_tvalid       (m_tvalid),
      .m_tready       (m_tready),
      .m_msg_type     (m_msg_type),
      .m_stock_locate (m_stock_locate),
      .m_order_ref    (m_order_ref),
      .m_new_order_ref(m_new_order_ref),
      .m_side         (m_side),
      .m_shares       (m_shares),
      .m_price        (m_price),
      .decode_error   (decode_error)
  );


endmodule
