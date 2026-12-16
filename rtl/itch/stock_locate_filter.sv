`timescale 1ns / 1ps

module stock_locate_filter #(
    parameter logic [15:0] TARGET_STOCK_LOCATE = 16'd1
) (
    // Upstream - ITCH Pipeline
    input  logic        s_tvalid,
    output logic        s_tready,
    input  logic [ 7:0] s_msg_type,
    input  logic [15:0] s_stock_locate,
    input  logic [63:0] s_order_ref,
    input  logic [63:0] s_new_order_ref,
    input  logic        s_side,
    input  logic [31:0] s_shares,
    input  logic [31:0] s_price,

    // Downstream - Order Book
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic [ 7:0] m_msg_type,
    output logic [15:0] m_stock_locate,
    output logic [63:0] m_order_ref,
    output logic [63:0] m_new_order_ref,
    output logic        m_side,
    output logic [31:0] m_shares,
    output logic [31:0] m_price
);

  logic match;
  assign m_msg_type = s_msg_type;
  assign m_order_ref = s_order_ref;
  assign m_stock_locate = s_stock_locate;
  assign m_new_order_ref = s_new_order_ref;
  assign m_side = s_side;
  assign m_shares = s_shares;
  assign m_price = s_price;

  assign match = (s_stock_locate == TARGET_STOCK_LOCATE);  //Comparator
  assign s_tready = !match || m_tready;
  assign m_tvalid = s_tvalid && match;

endmodule
