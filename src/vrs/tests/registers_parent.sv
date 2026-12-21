module controller(input clk, reset, input [3:0] a, output [3:0] left, right);
  registers dut(clk, reset, a, a, left, right);
endmodule
