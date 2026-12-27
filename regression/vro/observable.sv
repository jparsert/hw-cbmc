module compute(input sel, input [7:0] a,b, output [7:0] y);
  assign y = sel ? a*b : b;
endmodule

module masked(input sel, input [7:0] a,b, output [7:0] out);
  wire [7:0] v;
  compute u(sel,a,b,v);
  assign out = sel ? 8'd0 : v;
endmodule

module exposed(input sel, input [7:0] a,b, output [7:0] out, tap);
  wire [7:0] v;
  compute u(sel,a,b,v);
  assign out = sel ? 8'd0 : v;
  assign tap = v;
endmodule

module capture(input clk,sel, input [7:0] a,b, output reg [7:0] out);
  wire [7:0] v;
  compute u(sel,a,b,v);
  always @(posedge clk) out <= v;
endmodule

module guarded_capture(input clk,sel, input [7:0] a,b, output reg [7:0] out);
  wire [7:0] v;
  compute u(sel,a,b,v);
  always @(posedge clk) if (!sel) out <= v;
endmodule

module reconvergent(input sel, input [7:0] a,b, output [7:0] out);
  wire [7:0] v, left, right;
  compute u(sel,a,b,v);
  assign left = v ^ a;
  assign right = v ^ b;
  assign out = left ^ right;
endmodule

module temporal(input clk,d, input [7:0] a,b, output [7:0] out);
  reg sel, enable;
  initial sel = 0;
  initial enable = 1;
  always @(posedge clk) begin
    sel <= d;
    enable <= !d;
  end
  wire [7:0] v;
  compute u(sel,a,b,v);
  assign out = enable ? v : 8'd0;
endmodule

// A masked primary output does not excuse a different value in the register.
module mixed_capture(input clk,sel, input [7:0] a,b, output [7:0] out,
                     output reg [7:0] delayed);
  wire [7:0] v;
  compute u(sel,a,b,v);
  assign out = sel ? 8'd0 : v;
  always @(posedge clk) delayed <= v;
endmodule

// Both substitutions are safe in isolation, but cannot be composed.
module two_mux(input sel, input [7:0] a,b, output [7:0] y,z);
  assign y = sel ? ((a*b) | 8'd1) : b;
  assign z = sel ? ((a+b) | 8'd1) : b;
endmodule
module interaction(input sel, input [7:0] a,b, output out);
  wire [7:0] y,z;
  two_mux u(sel,a,b,y,z);
  assign out = sel && !y[0] && !z[0];
endmodule

module reset_driver(input sel,a,b, output rst_n);
  assign rst_n = sel ? a : b;
endmodule
module async_control(input clk,sel,a,b,d, output reg q);
  wire rst_n;
  reset_driver u(sel,a,b,rst_n);
  always @(posedge clk or negedge rst_n) if (!rst_n) q <= 0; else q <= d;
endmodule
