module controller(input clk, reset, input [3:0] a, b, output [3:0] y);
  reg sel;
  always @(posedge clk)
    if(reset) sel <= 1;
    else sel <= sel;
  choose dut(clk, reset, sel, a, b, y);
endmodule
