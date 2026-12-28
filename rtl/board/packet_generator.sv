`timescale 1ns / 1ps

// One frame per reset. The 100-byte ROM is packed in wire order, MSB first.
// No preamble, SFD, padding or FCS at the tickflow_top byte interface.
module packet_generator #(
    parameter int unsigned QUIET_BITS = 19
) (
    input  logic       clk,
    input  logic       rst_n,
    output logic [7:0] m_tdata,
    output logic       m_tvalid,
    input  logic       m_tready,
    output logic       m_tlast,
    output logic       first_fire,
    output logic       sent
);
  // Same fixture as tb_tickflow_perf.cpp, scenario "single".
  localparam logic [799:0] FRAME = {
      48'h01005e010101, 48'h020000000001, 16'h0800,               // Ethernet
      16'h4500, 16'd86, 16'd1, 16'h4000, 8'd64, 8'd17, 16'h8892, // IPv4
      32'hc0000201, 32'hef010101,
      16'd54321, 16'd12345, 16'd66, 16'd0,                       // UDP
      "TEST000001", 64'd1, 16'd1, 16'd36,                        // MoldUDP64
      "A", 16'd1, 16'd0, 48'd1, 64'd7,                           // ITCH Add
      "B", 32'd100, "TEST    ", 32'd10000
  };

  logic [QUIET_BITS-1:0] quiet_count;
  logic [6:0] byte_index;
  logic fire, done;

  // At 50 MHz, 19 bits allow about 10.5 ms for the reset button to settle.
  assign sent       = rst_n && done;
  assign m_tvalid   = rst_n && (&quiet_count) && !done;
  assign m_tlast    = m_tvalid && byte_index == 7'd99;
  assign m_tdata    = FRAME[799 - 8 * byte_index -: 8];
  assign fire       = m_tvalid && m_tready;
  assign first_fire = fire && byte_index == 0;

  always_ff @(posedge clk) begin
    if (!rst_n) begin
      quiet_count <= '0;
      byte_index  <= '0;
      done        <= 1'b0;
    end else begin
      if (!(&quiet_count)) quiet_count <= quiet_count + 1'b1;
      if (fire) begin
        if (m_tlast) done <= 1'b1;
        else byte_index <= byte_index + 1'b1;
      end
    end
  end
endmodule
