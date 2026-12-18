`timescale 1ns / 1ps

module itch_decoder (
    input logic clk,
    input logic rst_n,

    //Upstream
    input logic [63:0] s_tdata,
    input logic [7:0] s_tkeep,
    input logic s_tlast,
    input logic s_tvalid,
    output logic s_tready,
    input logic s_abort,

    //Downstream
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic [ 7:0] m_msg_type,
    output logic [15:0] m_stock_locate,
    output logic [63:0] m_order_ref,
    output logic [63:0] m_new_order_ref,  // type U only
    output logic        m_side,
    output logic [31:0] m_shares,
    output logic [31:0] m_price,
    output logic        decode_error
);

  //define letters
  //"A" == 8'h41 == 8'd65 no need to convert
  //only these types are supported so far
  //AFECXDU
  localparam logic [7:0] MSG_A = "A";
  localparam logic [7:0] MSG_F = "F";
  localparam logic [7:0] MSG_E = "E";
  localparam logic [7:0] MSG_C = "C";
  localparam logic [7:0] MSG_X = "X";
  localparam logic [7:0] MSG_D = "D";
  localparam logic [7:0] MSG_U = "U";

  // Expected message lengths in bytes
  localparam logic [5:0] LEN_A = 6'd36;
  localparam logic [5:0] LEN_F = 6'd40;
  localparam logic [5:0] LEN_E = 6'd31;
  localparam logic [5:0] LEN_C = 6'd36;
  localparam logic [5:0] LEN_X = 6'd23;
  localparam logic [5:0] LEN_D = 6'd19;
  localparam logic [5:0] LEN_U = 6'd35;

  //internal signals
  logic [63:0] buffer       [0:4];
  logic [ 2:0] beat_cnt;
  logic        skip_msg;
  logic        s_fire;
  logic        m_fire;
  logic [ 5:0] expected_len;
  logic        beat_ok;

  //define signals
  assign s_fire   = s_tready && s_tvalid;
  assign m_fire   = m_tready && m_tvalid;
  assign s_tready = !m_tvalid && !s_abort;

  always_comb begin : msg_validation
    expected_len = 0;
    beat_ok = 0;
    case (beat_cnt == 0 ? s_tdata[7:0] : buffer[0][7:0])  // extract msg type
      MSG_A:   expected_len = LEN_A;
      MSG_F:   expected_len = LEN_F;
      MSG_E:   expected_len = LEN_E;
      MSG_C:   expected_len = LEN_C;
      MSG_X:   expected_len = LEN_X;
      MSG_D:   expected_len = LEN_D;
      MSG_U:   expected_len = LEN_U;
      default: expected_len = 0;
    endcase

    if (expected_len != 6'd0 && beat_cnt <= 3'd4) begin
      if (beat_cnt < 3'((expected_len - 6'd1) >> 3)) begin
        //not the last beat
        beat_ok = (s_tkeep == 8'b1111_1111 && s_tlast == 0);
      end else if (beat_cnt == 3'((expected_len - 6'd1) >> 3)) begin
        //right on the last beat
        beat_ok = s_tlast && (s_tkeep == (8'hFF >> (6'd7 - ((expected_len - 6'd1) % 6'd8))));
      end else begin
        beat_ok = 0;
      end
    end

    // Byte 19 of Add and Add with MPID is the wire side.
    if (beat_cnt == 3'd2 && (buffer[0][7:0] == MSG_A || buffer[0][7:0] == MSG_F)
        && s_tdata[31:24] != "B" && s_tdata[31:24] != "S")
      beat_ok = 1'b0;

  end
  always_ff @(posedge clk or negedge rst_n) begin : state_register
    if (!rst_n) begin
      buffer   <= '{default: 0};
      beat_cnt <= '0;
      skip_msg <= '0;
      m_tvalid <= '0;
      decode_error <= 1'b0;
    end else begin
      // Skip unimplemented types without marking the feed corrupt.
      decode_error <= s_fire && !skip_msg && expected_len != 0 && !beat_ok;
      if (m_fire) begin
        m_tvalid <= '0;
      end
      if (s_abort) begin
        beat_cnt <= '0;
        skip_msg <= '0;
      end else if (s_fire) begin
        if (skip_msg) begin
          if (s_tlast) begin
            skip_msg <= '0;
            beat_cnt <= '0;
            buffer   <= '{default: 0};
          end
        end else if (!beat_ok) begin
          beat_cnt <= '0;
          skip_msg <= !s_tlast;
        end else begin
          //legal beats
          buffer[beat_cnt] <= s_tdata;
          if (s_tlast) begin
            beat_cnt <= '0;
            m_tvalid <= 1'b1;
          end else begin
            beat_cnt <= beat_cnt + 1'b1;
          end
        end
      end
    end
  end

  always_comb begin : msg_extraction
    m_msg_type = '0;
    m_stock_locate = '0;
    m_order_ref = '0;
    m_new_order_ref = '0;
    m_side = '0;
    m_shares = '0;
    m_price = '0;

    if (m_tvalid) begin
      m_msg_type = buffer[0][7:0];
      m_stock_locate = {buffer[0][15:8], buffer[0][23:16]};
      m_order_ref = {
        buffer[1][31:24],
        buffer[1][39:32],
        buffer[1][47:40],
        buffer[1][55:48],
        buffer[1][63:56],
        buffer[2][7:0],
        buffer[2][15:8],
        buffer[2][23:16]
      };

      case (m_msg_type)
        MSG_A, MSG_F: begin
          m_side   = (buffer[2][31:24] == "B");
          m_shares = {buffer[2][39:32], buffer[2][47:40], buffer[2][55:48], buffer[2][63:56]};
          m_price  = {buffer[4][7:0], buffer[4][15:8], buffer[4][23:16], buffer[4][31:24]};
        end
        MSG_E, MSG_C, MSG_X: begin
          m_shares = {buffer[2][31:24], buffer[2][39:32], buffer[2][47:40], buffer[2][55:48]};
        end
        MSG_D:   ;
        MSG_U: begin
          m_new_order_ref = {
            buffer[2][31:24],
            buffer[2][39:32],
            buffer[2][47:40],
            buffer[2][55:48],
            buffer[2][63:56],
            buffer[3][7:0],
            buffer[3][15:8],
            buffer[3][23:16]
          };
          m_shares = {buffer[3][31:24], buffer[3][39:32], buffer[3][47:40], buffer[3][55:48]};
          m_price = {buffer[3][63:56], buffer[4][7:0], buffer[4][15:8], buffer[4][23:16]};
        end
        default: ;
      endcase
    end
  end

endmodule
