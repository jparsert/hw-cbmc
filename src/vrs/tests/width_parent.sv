module controller(input clk, reset, request, output [7:0] value);
  wire step = request && value < 13;
  wide_counter dut(clk, reset, step, value);
endmodule
