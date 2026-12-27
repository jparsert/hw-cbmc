module clamp(input [7:0] x, limit, output [7:0] y);
  assign y = x > limit ? limit : x;
endmodule

module bounded_pair(input [7:0] a, b, output [7:0] y);
  clamp u({1'b0,a[6:0]}, {1'b1,b[6:0]}, y);
endmodule

module tracking(input clk, input [7:0] d, output [7:0] y);
  reg [7:0] a, b;
  initial a = 0;
  initial b = 1;
  always @(posedge clk) begin
    a <= {1'b0,d[6:0]};
    b <= {1'b1,d[6:0]};
  end
  clamp u(a,b,y);
endmodule

module unrestricted_pair(input [7:0] x, limit, output [7:0] y);
  clamp u(x,limit,y);
endmodule

module select_pair(input sel, input [7:0] a,b, output [7:0] y);
  assign y = sel ? a : b;
endmodule

module conditional_equal(input sel, input [7:0] x,z, output [7:0] y);
  select_pair u(sel,x,sel ? z : x,y);
endmodule

module nested_mux(input en, input [7:0] x, y, output [7:0] result);
  assign result = en ? ((x > y) ? x*y : x) : y;
endmodule

module guarded_order(input [7:0] x, y, output [7:0] result);
  nested_mux u(x <= y, x, y, result);
endmodule

// Both clamp arms are reachable, but x first exceeds the limit at step 2.
module delayed_order(input clk, output [7:0] y);
  reg [7:0] count;
  initial count = 0;
  always @(posedge clk) count <= count + 1'b1;
  clamp u(count,8'd1,y);
endmodule
