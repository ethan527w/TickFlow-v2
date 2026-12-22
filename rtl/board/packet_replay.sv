module packet_replay #(
    parameter int unsigned QUIET_BITS  = 19,
    parameter int unsigned NUM_PACKETS = 9,
    parameter int unsigned ROM_DEPTH   = 1024,

    parameter string DATA_FILE = "packets.mem",
    parameter string LEN_FILE  = "lengths.mem"
) (
    input logic clk,
    input logic rst_n,

    output logic [7:0] m_tdata,
    output logic       m_tvalid,
    input  logic       m_tready,
    output logic       m_tlast,

    output logic first_fire,
    output logic sent
);

  // Packet ROM
  logic [ 7:0] packet_rom[  0:ROM_DEPTH-1];
  //Length ROM
  logic [15:0] length_rom[0:NUM_PACKETS-1];

  initial begin
    $readmemh(DATA_FILE, packet_rom);
    $readmemh(LEN_FILE, length_rom);
  end

  logic [QUIET_BITS-1:0] quiet_count;
  logic [$clog2(ROM_DEPTH)-1:0] rom_addr;
  logic [$clog2(NUM_PACKETS)-1:0] packet_idx;
  logic [15:0] byte_idx;
  logic [15:0] packet_len;
  logic fire;
  logic rom_en;
  logic last_packet;

  typedef enum logic [1:0] {
    IDLE,
    LOAD,
    SEND,
    DONE
  } state_t;

  state_t curr_state, next_state;

  assign fire = m_tvalid && m_tready;
  assign last_packet = (packet_idx == $bits(packet_idx)'(NUM_PACKETS - 1));
  assign rom_en = (curr_state == LOAD) || (fire && !m_tlast);
  assign m_tvalid = (curr_state == SEND);
  assign m_tlast = m_tvalid && (byte_idx == packet_len - 1);
  assign first_fire = fire && (packet_idx == 0) && (byte_idx == 0);
  assign sent = (curr_state == DONE);

  always_ff @(posedge clk or negedge rst_n) begin : counter_and_pointer
    if (!rst_n) begin
      quiet_count <= '0;
      rom_addr <= '0;
      packet_idx <= '0;
      byte_idx <= '0;
    end else begin
      if (curr_state == IDLE && !(&quiet_count)) quiet_count <= quiet_count + 1'b1;
      if (rom_en) begin
        m_tdata  <= packet_rom[rom_addr];
        rom_addr <= rom_addr + 1'b1;
      end
      if (curr_state == LOAD) packet_len <= length_rom[packet_idx];

      if (fire) begin
        if (m_tlast) begin
          byte_idx <= '0;

          if (!last_packet) packet_idx <= packet_idx + 1'b1;
        end else begin
          byte_idx <= byte_idx + 1'b1;
        end
      end
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin : curr_state_register
    if (!rst_n) begin
      curr_state <= IDLE;
    end else begin
      curr_state <= next_state;
    end
  end

  always_comb begin : next_state_register
    next_state = curr_state;
    case (curr_state)
      IDLE: begin
        if (rst_n && (&quiet_count) && !sent) begin
          next_state = LOAD;
        end
      end
      LOAD: begin
        next_state = SEND;
      end
      SEND: begin
        if (fire && m_tlast && !last_packet) begin
          next_state = LOAD;
        end else if (fire && m_tlast && last_packet) begin
          next_state = DONE;
        end
      end
      DONE: begin
        //waiting for the board reset signal
      end
      default: ;
    endcase
  end
endmodule
