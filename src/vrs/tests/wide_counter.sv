module wide_counter(input clk, reset, step, output [7:0] value);
  reg [7:0] q;
  always @(posedge clk)
    if (reset) q <= 0;
    else if (step) q <= q + 1'b1;
  assign value = q;
endmodule
