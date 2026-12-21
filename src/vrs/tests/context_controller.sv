module controller(input clk, reset, request, bypass, output [2:0] value, output flag);
  wire enable = request && (bypass || value != 3);
  counter dut(clk, reset, enable, value, flag);
endmodule
