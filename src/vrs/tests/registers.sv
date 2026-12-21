module registers(input clk, reset, input [3:0] a, b,
                 output [3:0] left, right);
  reg [3:0] x;
  reg [3:0] y;
  always @(posedge clk)
    if (reset) x <= 0;
    else x <= a;
  always @(posedge clk)
    if (reset) y <= 0;
    else y <= b;
  assign left = x;
  assign right = y;
endmodule
