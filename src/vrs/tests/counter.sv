module counter(input clk, reset, step, output [2:0] value, output flag);
  reg [2:0] q;
  always @(posedge clk)
    if (reset) q <= 0;
    else if (step) q <= q + 1'b1;
  assign value = q;
  assign flag = |q;
endmodule
