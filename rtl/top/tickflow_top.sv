`timescale 1ns / 1ps
module tickflow_top #(
    parameter logic [15:0] TARGET_PORT         = 16'd12345,
    parameter logic [15:0] TARGET_STOCK_LOCATE = 16'd1
) (
    input logic clk,
    input logic rst_n,

    // Ethernet byte stream
    input  logic [7:0] s_tdata,
    input  logic       s_tlast,
    input  logic       s_tvalid,
    output logic       s_tready,

    // BBO output and feed status
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic        m_bid_valid,
    output logic [31:0] m_bid_price,
    output logic [38:0] m_bid_share,
    output logic        m_ask_valid,
    output logic [31:0] m_ask_price,
    output logic [38:0] m_ask_share,
    output logic        m_status_stable,  // Sticky local book health
    output logic        pkg_lost,         // Independent sequence mismatch pulse
    output logic        book_valid,       // Live trust signal, independent of BBO handshakes
    output logic        framing_error,    // Selected datagram or MoldUDP64 framing error
    output logic        decode_error      // Malformed supported ITCH message
);
  // Gearbox -> Skid Buffer
  logic [63:0] gb_tdata;
  logic [ 7:0] gb_tkeep;
  logic        gb_tvalid;
  logic        gb_tready;
  logic        gb_tlast;

  // Skid Buffer -> Parser
  logic [63:0] skid_tdata;
  logic [ 7:0] skid_tkeep;
  logic        skid_tvalid;
  logic        skid_tready;
  logic        skid_tlast;

  // Parser -> ITCH Pipeline
  logic [63:0] udp_tdata;
  logic [ 7:0] udp_tkeep;
  logic        udp_tvalid;
  logic        udp_tready;
  logic        udp_tlast;

  // ITCH Pipeline -> Stock Locate Filter
  logic        event_tvalid;
  logic        event_tready;
  logic [ 7:0] event_msg_type;
  logic [15:0] event_stock_locate;
  logic [63:0] event_order_ref;
  logic [63:0] event_new_order_ref;
  logic        event_side;
  logic [31:0] event_shares;
  logic [31:0] event_price;

  // Stock Locate Filter -> Order Book
  logic        filtered_valid;
  logic        filtered_ready;
  logic        book_tvalid;
  logic        book_tready;
  logic [ 7:0] book_msg_type;
  logic [15:0] book_stock_locate;
  logic [63:0] book_order_ref;
  logic [63:0] book_new_order_ref;
  logic        book_side;
  logic [31:0] book_shares;
  logic [31:0] book_price;

  // Check feed integrity before stock selection. Include each pulse itself
  // so the consumer never sees an extra trusted cycle on detection.
  logic datagram_error, mold_error, feed_error, feed_fault;
  logic snapshot_valid, snapshot_ready, held_snapshot;
  assign framing_error = datagram_error || mold_error;
  assign feed_error = pkg_lost || framing_error || decode_error;

  always_ff @(posedge clk) begin
    if (!rst_n) begin
      feed_fault     <= 1'b0;
      held_snapshot  <= 1'b0;
    end else begin
      if (feed_error) feed_fault <= 1'b1;
      held_snapshot <= m_tvalid && !m_tready;
    end
  end

  assign book_valid = rst_n && !feed_error && !feed_fault && m_status_stable;

  // Keep draining the feed after a fault without admitting new book updates.
  assign book_tvalid    = filtered_valid && book_valid;
  assign filtered_ready = book_tready || !book_valid;

  // Preserve a previously offered transfer under backpressure. The consumer
  // must also check book_valid. Discard any result still in flight at fault.
  // A feed fault preserves a stalled offer. Reset cancels even that offer.
  assign m_tvalid       = rst_n && snapshot_valid && (book_valid || held_snapshot);
  assign snapshot_ready = m_tready || (!book_valid && !held_snapshot);

  axis_gearbox_8_to_64 u_gearbox (
      .clk     (clk),
      .rst_n   (rst_n),
      .s_tdata (s_tdata),
      .s_tlast (s_tlast),
      .s_tvalid(s_tvalid),
      .s_tready(s_tready),
      .m_tdata (gb_tdata),
      .m_tkeep (gb_tkeep),
      .m_tlast (gb_tlast),
      .m_tvalid(gb_tvalid),
      .m_tready(gb_tready)
  );

  axis_skid_buffer #(
      .DATA_WIDTH(64),
      .KEEP_WIDTH(8)
  ) u_skid (
      .clk     (clk),
      .rst_n   (rst_n),
      .s_tdata (gb_tdata),
      .s_tkeep (gb_tkeep),
      .s_tlast (gb_tlast),
      .s_tvalid(gb_tvalid),
      .s_tready(gb_tready),
      .m_tdata (skid_tdata),
      .m_tkeep (skid_tkeep),
      .m_tlast (skid_tlast),
      .m_tvalid(skid_tvalid),
      .m_tready(skid_tready)
  );

  eth_ipv4_udp_parser #(
      .TARGET_PORT(TARGET_PORT)
  ) u_parse (
      .clk     (clk),
      .rst_n   (rst_n),
      .s_tdata (skid_tdata),
      .s_tkeep (skid_tkeep),
      .s_tlast (skid_tlast),
      .s_tvalid(skid_tvalid),
      .s_tready(skid_tready),
      .m_tdata (udp_tdata),
      .m_tkeep (udp_tkeep),
      .m_tlast (udp_tlast),
      .m_tvalid(udp_tvalid),
      .m_tready(udp_tready),
      .datagram_error(datagram_error)
  );

  itch_pipeline u_itch_pipeline (
      .clk            (clk),
      .rst_n          (rst_n),
      .s_tdata        (udp_tdata),
      .s_tkeep        (udp_tkeep),
      .s_tlast        (udp_tlast),
      .s_tvalid       (udp_tvalid),
      .s_tready       (udp_tready),
      .m_tvalid       (event_tvalid),
      .m_tready       (event_tready),
      .m_msg_type     (event_msg_type),
      .m_stock_locate (event_stock_locate),
      .m_order_ref    (event_order_ref),
      .m_new_order_ref(event_new_order_ref),
      .m_side         (event_side),
      .m_shares       (event_shares),
      .m_price        (event_price),
      .pkg_lost       (pkg_lost),
      .framing_error  (mold_error),
      .decode_error   (decode_error)
  );

  stock_locate_filter #(
      .TARGET_STOCK_LOCATE(TARGET_STOCK_LOCATE)
  ) u_filter (
      .s_tvalid       (event_tvalid),
      .s_tready       (event_tready),
      .s_msg_type     (event_msg_type),
      .s_stock_locate (event_stock_locate),
      .s_order_ref    (event_order_ref),
      .s_new_order_ref(event_new_order_ref),
      .s_side         (event_side),
      .s_shares       (event_shares),
      .s_price        (event_price),
      .m_tvalid       (filtered_valid),
      .m_tready       (filtered_ready),
      .m_msg_type     (book_msg_type),
      .m_stock_locate (book_stock_locate),
      .m_order_ref    (book_order_ref),
      .m_new_order_ref(book_new_order_ref),
      .m_side         (book_side),
      .m_shares       (book_shares),
      .m_price        (book_price)
  );

  order_book u_order_book (
      .clk            (clk),
      .rst_n          (rst_n),
      .s_tvalid       (book_tvalid),
      .s_tready       (book_tready),
      .s_msg_type     (book_msg_type),
      .s_stock_locate (book_stock_locate),
      .s_order_ref    (book_order_ref),
      .s_new_order_ref(book_new_order_ref),
      .s_side         (book_side),
      .s_shares       (book_shares),
      .s_price        (book_price),
      .m_tvalid       (snapshot_valid),
      .m_tready       (snapshot_ready),
      .m_bid_valid    (m_bid_valid),
      .m_bid_price    (m_bid_price),
      .m_bid_share    (m_bid_share),
      .m_ask_valid    (m_ask_valid),
      .m_ask_price    (m_ask_price),
      .m_ask_share    (m_ask_share),
      .m_status_stable(m_status_stable)
  );

endmodule
