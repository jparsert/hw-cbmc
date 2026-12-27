`include "width.svh"
module top(input logic clk, input logic [15:0] d,
           output logic [7:0] a, output logic [15:0] b);
  leaf #(.W(`SMALL)) left(clk, d[7:0], a);
  leaf #(.W(`LARGE)) right(clk, d, b);
endmodule
