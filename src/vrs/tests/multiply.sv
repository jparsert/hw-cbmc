module multiply(input clk, reset, input [3:0] x, input [2:0] factor,
                output [6:0] result);
  assign result = x * factor;
endmodule
