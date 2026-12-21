module controller(input clk, reset, input [3:0] x, output [6:0] result);
  multiply dut(clk, reset, x, 3'd3, result);
endmodule
