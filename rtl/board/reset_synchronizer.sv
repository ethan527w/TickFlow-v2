`timescale 1ns / 1ps

// Asynchronous assertion, synchronous release on the third clean clock edge.
module reset_synchronizer (
    input  logic clk,
    input  logic async_rst_n,
    output logic rst_n
);
  (* ASYNC_REG = "TRUE", SHREG_EXTRACT = "NO" *)
  logic [2:0] release_pipe = '0;

  always_ff @(posedge clk or negedge async_rst_n) begin
    if (!async_rst_n) release_pipe <= '0;
    else release_pipe <= {release_pipe[1:0], 1'b1};
  end

  assign rst_n = release_pipe[2];
endmodule
