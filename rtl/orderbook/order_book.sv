`timescale 1ns / 1ps

module order_book (
    //this orderbook is event driven
    //this orderbook use Full Recalculation due to the existance of type U
    //that is, can't do it in flow because order can be cancelled
    //for hash table, I used fast insert (insert at empty AND TOMBSTONE)

    /*
    INSERT: A,F
    REDUCE: E,C,X
    DELETE: D
    REPLACE: U (Deferred development)
    */
    input logic clk,
    input logic rst_n,

    //upstresam - decoder
    //maybe FIFO in the future
    input  logic        s_tvalid,
    output logic        s_tready,
    input  logic [ 7:0] s_msg_type,
    input  logic [15:0] s_stock_locate,
    input  logic [63:0] s_order_ref,
    input  logic [63:0] s_new_order_ref,  // type U only
    input  logic        s_side,
    input  logic [31:0] s_shares,
    input  logic [31:0] s_price,

    //Downstream - output BBO to trading strategy
    //so it depends on the trading strategy
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic        m_bid_valid,
    output logic [31:0] m_bid_price,
    output logic [38:0] m_bid_share,     //sum of all best bid so 128x(2^32-1), 128 is #of slot
    output logic        m_ask_valid,
    output logic [31:0] m_ask_price,
    output logic [38:0] m_ask_share,
    output logic        m_status_stable  // 0 if order book is untrustable
);

  typedef enum logic [2:0] {
    IDLE = 3'b000,
    LOOKUP = 3'b001,
    UPDATE = 3'b010,
    BBO_SCAN = 3'b011,
    OUTPUT = 3'b100,
    REPLACE_LOOKUP = 3'b101,
    REPLACE_COMMIT = 3'b110
  } order_book_t;

  order_book_t curr_state, next_state;

  typedef struct packed {
    logic [7:0]  msg_type;
    logic [15:0] stock_locate;
    logic [63:0] order_ref;
    logic [63:0] new_order_ref;  // for REPLACE only, other == 0
    logic        side;
    logic [31:0] shares;
    logic [31:0] price;
  } itch_msg_t;

  itch_msg_t curr_msg;

  typedef enum logic [1:0] {
    EMPTY,
    OCCUPIED,
    DELETED
  } slot_state_t;

  typedef struct packed {
    logic [63:0] order_ref;
    logic        side;
    logic [31:0] shares;
    logic [31:0] price;
  } order_entry_t;
  //Separate State Architecture
  order_entry_t order_table[0:127];  //hash table itself
  slot_state_t  slot_states[0:127];  //state of the entries

  typedef struct packed {
    logic        valid;
    logic [31:0] price;
    logic [38:0] shares;
  } best_quote_t;

  best_quote_t best_bid;
  best_quote_t best_ask;
  //localparam - for easier coding
  localparam logic [7:0] MSG_ADD      = 8'h41;
  localparam logic [7:0] MSG_ADD_MPID = 8'h46;
  localparam logic [7:0] MSG_EXEC     = 8'h45;
  localparam logic [7:0] MSG_EXEC_P   = 8'h43;
  localparam logic [7:0] MSG_CANCEL   = 8'h58;
  localparam logic [7:0] MSG_DELETE   = 8'h44;
  localparam logic [7:0] MSG_REPLACE  = 8'h55;

  //internal signal declaration
  logic [6:0] curr_probe_idx;  // 0-127
  logic [7:0] probe_count;  // 0-128
  logic       free_found;
  logic [6:0] free_idx;  // 0-127
  logic       match_found;
  logic [6:0] match_idx;  // 0-127
  logic [6:0] bbo_scan_idx;  // 0-127
  logic       s_fire;
  logic       m_fire;
  //wiring output
  assign s_fire = s_tvalid && s_tready;
  assign m_fire = m_tvalid && m_tready;

  assign m_bid_valid = best_bid.valid;
  assign m_bid_price = best_bid.price;
  assign m_bid_share = best_bid.shares;
  assign m_ask_valid = best_ask.valid;
  assign m_ask_price = best_ask.price;
  assign m_ask_share = best_ask.shares;

  assign m_tvalid = (curr_state == OUTPUT);
  assign s_tready = (curr_state == IDLE);


  always_ff @(posedge clk or negedge rst_n) begin : state_register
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
        if (s_fire) begin
          next_state = LOOKUP;
        end
      end
      LOOKUP: begin
        if (slot_states[curr_probe_idx] == EMPTY) begin
          //Best senario: An EMPTY slot terminates all lookup operations.
          next_state = UPDATE;
        end else if (
        (curr_msg.msg_type == MSG_ADD ||
         curr_msg.msg_type == MSG_ADD_MPID) &&
        slot_states[curr_probe_idx] == DELETED
        ) begin
          //first tombstone
          next_state = UPDATE;
        end else if (
        slot_states[curr_probe_idx] == OCCUPIED &&
        order_table[curr_probe_idx].order_ref == curr_msg.order_ref
        ) begin
          // A valid order reference matches. msg already existed
          next_state = UPDATE;
        end else if (probe_count == 8'd127) begin
          //all scanned
          next_state = UPDATE;
        end
      end
      UPDATE: begin
        case (curr_msg.msg_type)
          MSG_ADD, MSG_ADD_MPID: begin  //add
            if (free_found && !match_found && curr_msg.shares != 0) next_state = BBO_SCAN;
            else next_state = IDLE;
          end
          MSG_EXEC, MSG_EXEC_P, MSG_CANCEL: begin  //change share
            if (match_found && curr_msg.shares <= order_table[match_idx].shares)
              next_state = BBO_SCAN;
            else next_state = IDLE;
          end
          MSG_DELETE: begin  //delete
            if (match_found) next_state = BBO_SCAN;
            else next_state = IDLE;
          end
          MSG_REPLACE: begin
            if (match_found &&
                curr_msg.new_order_ref != curr_msg.order_ref &&
                curr_msg.shares != 0) begin
              next_state = REPLACE_LOOKUP;
            end else begin
              next_state = IDLE;
            end
          end
          default: next_state = IDLE;

        endcase
      end
      REPLACE_LOOKUP: begin
        if (
        slot_states[curr_probe_idx] == EMPTY ||
        slot_states[curr_probe_idx] == DELETED ||
        curr_probe_idx == match_idx
        ) begin
          // Found a reusable slot
          next_state = REPLACE_COMMIT;

        end else if (
        slot_states[curr_probe_idx] == OCCUPIED &&
        order_table[curr_probe_idx].order_ref ==
            curr_msg.new_order_ref
    ) begin
          //a duplicate new order reference
          next_state = REPLACE_COMMIT;

        end else if (probe_count == 8'd127) begin
          //the hard stop
          next_state = REPLACE_COMMIT;
        end
      end
      REPLACE_COMMIT: begin
        if (free_found && match_found) begin
          next_state = BBO_SCAN;
        end else begin
          next_state = IDLE;
        end
      end
      BBO_SCAN: begin
        if (bbo_scan_idx == 7'd127) begin
          next_state = OUTPUT;
        end
      end
      OUTPUT: begin
        if (m_fire) begin
          next_state = IDLE;
        end
      end
      default: next_state = IDLE;
    endcase
  end

  always_ff @(posedge clk or negedge rst_n) begin : msg_capture
    if (!rst_n) begin
      curr_msg <= '0;
    end else if (s_fire) begin
      curr_msg <= '{
          msg_type: s_msg_type,
          stock_locate: s_stock_locate,
          order_ref: s_order_ref,
          new_order_ref: s_new_order_ref,
          side: s_side,
          shares: s_shares,
          price: s_price
      };
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin : hash_probing
    //curr_probe_idx, probe_count, free_found, free_idx, match_found, match_idx
    if (!rst_n) begin
      curr_probe_idx <= '0;
      probe_count <= '0;
      free_found <= '0;
      free_idx <= '0;
      match_found <= '0;
      match_idx <= '0;
    end else if (s_fire) begin
      //initiate a new loop
      curr_probe_idx <= s_order_ref[6:0];  //start from hash index
      //so far my hash function is just taking the first 7 width
      probe_count <= '0;
      free_found <= '0;
      free_idx <= '0;
      match_found <= '0;
      match_idx <= '0;
    end else if (curr_state == LOOKUP) begin
      case (slot_states[curr_probe_idx])
        EMPTY, DELETED: begin
          if (!free_found) begin
            free_found <= 1'b1;
            free_idx   <= curr_probe_idx;
          end
        end
        OCCUPIED: begin
          if (order_table[curr_probe_idx].order_ref == curr_msg.order_ref) begin
            //can't be s_order_ref or curr_msg.ref because it's not the processING msg
            match_found <= 1'b1;
            match_idx   <= curr_probe_idx;
          end
        end
        default: ;
      endcase
      if (next_state == LOOKUP) begin
        curr_probe_idx <= curr_probe_idx + 7'd1;
        probe_count    <= probe_count + 8'd1;
      end
    end else if (curr_state == UPDATE && next_state == REPLACE_LOOKUP) begin
      curr_probe_idx <= curr_msg.new_order_ref[6:0];
      probe_count    <= '0;
      free_found     <= '0;
      free_idx       <= '0;
    end else if (curr_state == REPLACE_LOOKUP) begin
      if (slot_states[curr_probe_idx] == EMPTY ||
      slot_states[curr_probe_idx] == DELETED ||
      curr_probe_idx == match_idx) begin
        free_found <= 1'b1;
        free_idx   <= curr_probe_idx;
      end
      if (next_state == REPLACE_LOOKUP) begin
        curr_probe_idx <= curr_probe_idx + 1'b1;
        probe_count <= probe_count + 1'b1;
      end
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin : table_manipulation
    if (!rst_n) begin
      for (int i = 0; i < 128; i++) begin
        slot_states[i] <= EMPTY;
      end
    end else if (curr_state == UPDATE && next_state == BBO_SCAN) begin
      //legitimacy confirme, no need to carry another check
      case (curr_msg.msg_type)
        MSG_ADD, MSG_ADD_MPID: begin
          // Insert
          slot_states[free_idx] <= OCCUPIED;
          order_table[free_idx] <= order_entry_t'{
              order_ref: curr_msg.order_ref,
              side: curr_msg.side,
              shares: curr_msg.shares,
              price: curr_msg.price
          };
        end
        MSG_EXEC, MSG_EXEC_P, MSG_CANCEL: begin
          // Reduce
          if (order_table[match_idx].shares == curr_msg.shares) begin
            slot_states[match_idx] <= DELETED;
          end else begin
            order_table[match_idx].shares <= order_table[match_idx].shares - curr_msg.shares;
          end
        end
        MSG_DELETE: begin
          // Delete
          slot_states[match_idx] <= DELETED;
        end
        default: ;
      endcase
    end else if (curr_state == REPLACE_COMMIT && next_state == BBO_SCAN) begin
      //replacement msg
      if (match_idx == free_idx) begin
        //replace in the same spot
        order_table[match_idx].order_ref <= curr_msg.new_order_ref;
        order_table[match_idx].price <= curr_msg.price;
        order_table[match_idx].shares <= curr_msg.shares;
      end else begin
        slot_states[match_idx] <= DELETED;
        slot_states[free_idx] <= OCCUPIED;
        order_table[free_idx] <= order_entry_t'{
            order_ref: curr_msg.new_order_ref,
            side: order_table[match_idx].side,
            shares: curr_msg.shares,
            price: curr_msg.price
        };
      end
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin : bbo_scan
    //best_bid, best_ask, bbo_scan_idx
    if (!rst_n) begin
      best_bid <= '0;
      best_ask <= '0;
      bbo_scan_idx <= '0;
    end else if ((curr_state == UPDATE || curr_state == REPLACE_COMMIT) && next_state == BBO_SCAN) begin
      //initiate a new BBO scan
      bbo_scan_idx <= '0;
      best_bid     <= '0;
      best_ask     <= '0;
    end else if (curr_state == BBO_SCAN) begin
      if (slot_states[bbo_scan_idx] == OCCUPIED) begin
        if (order_table[bbo_scan_idx].side == 1'b1) begin
          //BUY - best BID
          if (best_bid.valid == 0 || order_table[bbo_scan_idx].price > best_bid.price) begin
            best_bid.valid  <= 1'b1;
            best_bid.price  <= order_table[bbo_scan_idx].price;
            best_bid.shares <= {7'd0, order_table[bbo_scan_idx].shares};
          end else if (order_table[bbo_scan_idx].price == best_bid.price) begin
            best_bid.shares <= best_bid.shares + {7'd0, order_table[bbo_scan_idx].shares};
          end
        end else begin
          //SELL - best ASK
          if (best_ask.valid == 0 || order_table[bbo_scan_idx].price < best_ask.price) begin
            best_ask.valid  <= 1'b1;
            best_ask.price  <= order_table[bbo_scan_idx].price;
            best_ask.shares <= {7'd0, order_table[bbo_scan_idx].shares};
          end else if (order_table[bbo_scan_idx].price == best_ask.price) begin
            best_ask.shares <= best_ask.shares + {7'd0, order_table[bbo_scan_idx].shares};
          end
        end
      end
      if (next_state == BBO_SCAN) begin
        bbo_scan_idx <= bbo_scan_idx + 1'b1;
      end
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin : status_register
    if (!rst_n) begin
      m_status_stable <= 1'b1;
    end else if ((curr_state == UPDATE || curr_state == REPLACE_COMMIT) && next_state == IDLE) begin
      m_status_stable <= 1'b0;
    end
  end




endmodule
