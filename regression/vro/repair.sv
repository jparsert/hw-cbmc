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

module products(input [7:0] a,b,k, output [7:0] y,z);
  assign y = a*k;
  assign z = b*k;
endmodule

module small_set(input [7:0] a,b,input [1:0] mode, output [7:0] y,z);
  wire [7:0] k = mode[1] ? 8'd5 : (mode[0] ? 8'd2 : 8'd0);
  products u(a,b,k,y,z);
endmodule

// Unobserved secondary storage still violates the auxiliary state relation.
module hidden_copy(input clk,sel, input [7:0] a,b,c, output [7:0] y);
  wire [7:0] payload;
  pipeline u(clk,sel,a,b,c,payload);
  reg [7:0] saved;
  always @(posedge clk) saved <= payload;
  assign y = a;
endmodule
