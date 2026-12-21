module controller(input clk, reset, request, output [2:0] value, output flag);
  // Admit requests until the count saturates, then wait for reset.
  wire enable = request && (value != 3);
  counter dut(clk, reset, enable, value, flag);
endmodule
