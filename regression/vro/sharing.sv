module dual(input e, f, input [7:0] a,b,c,d, output [7:0] x,y);
  assign x = e ? a*b : 8'd0;
  assign y = f ? c*d : 8'd0;
endmodule

module exclusive(input e, input [7:0] a,b,c,d, output [7:0] x,y);
  dual u(e,!e,a,b,c,d,x,y);
endmodule

module overlap(input e,f, input [7:0] a,b,c,d, output [7:0] x,y);
  dual u(e,f,a,b,(e && f) ? a : c,(e && f) ? (b << 3'd1) : d,x,y);
endmodule

module unrestricted(input e,f, input [7:0] a,b,c,d, output [7:0] x,y);
  dual u(e,f,a,b,c,d,x,y);
endmodule

module dependent(input e, input [7:0] a,b,c, output [7:0] x,y);
  assign x = e ? a*b : 8'd1;
  assign y = e ? 8'd0 : x*c;
endmodule

module dependency_check(input e, input [7:0] a,b,c, output [7:0] x,y);
  dependent u(e,a,b,c,x,y);
endmodule
