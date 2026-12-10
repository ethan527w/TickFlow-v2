# Requirement of files and modules

This project, the Tickflow, is a flow-orderbook system that reads the NASDAQ ITCH protocol. 

I've decided to seperate the development into multiple modules. Generally four big parts: the entrance (AXI4-Stream+ITCH Protocol), the order book (literally), the output module (OUCH Protocol), and the output-confirming part (OUCH+TCP/IP)

It's foreseenable that the first several parts will be easier to implement than the later OUCH/TCPIP part. And whatever which part I'm doing, making sure the definition of each module, SV file, testbenches, and even internal signals is crucial. That's the main point of making this requirement markdown file. 

So, I'll start with the order book part since I realized the imporatance of definition requirement in the order book part. 

## Order Book

The central function of this module is to 

1. get the message from the previous modules
2. process information and match the best ask and bid
3. generate BBO and pass it to the stragedy module

### order_book.sv

input and output - handshakes and necessary info exchange
```sv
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
```