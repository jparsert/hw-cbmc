module choose(input clk, reset, sel, input [3:0] a, b, output [3:0] y);
  assign y = sel ? a : b;
endmodule
