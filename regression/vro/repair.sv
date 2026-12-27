module arithmetic_arm(input sel, input [7:0] a,b,c, output [7:0] y);
  assign y = sel ? a*b : c;
endmodule

module twice(input sel, input [7:0] a,b,c, output [7:0] y);
  arithmetic_arm u(sel,a,sel ? 8'd2 : b,c,y);
endmodule

module unrestricted(input sel, input [7:0] a,b,c, output [7:0] y);
  arithmetic_arm u(sel,a,b,c,y);
endmodule

module pipeline(input clk,sel, input [7:0] a,b,c, output reg [7:0] payload);
  always @(posedge clk) payload <= sel ? a*b : c;
endmodule

module bubble(input clk,sel, input [7:0] a,b,c, output [7:0] y);
  wire [7:0] payload;
  reg valid;
  always @(posedge clk) valid <= !sel;
  pipeline u(clk,sel,a,b,c,payload);
  assign y = valid ? payload : 8'd0;
endmodule

module leak(input clk,sel, input [7:0] a,b,c, output [7:0] y);
  pipeline u(clk,sel,a,b,c,y);
endmodule
