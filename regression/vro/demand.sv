module arithmetic(input [7:0] a,b,output [7:0] p);
  assign p=a*b;
endmodule
module low(input [7:0] a,b,output [3:0] y);
  wire [7:0] p,q;
  arithmetic u(a,b,p);
  assign q=p+8'd1;
  assign y=q[3:0];
endmodule
module high(input clk,input [7:0] a,b,output [3:0] y,output reg flag);
  wire [7:0] p;
  arithmetic u(a,b,p);
  assign y=p[3:0];
  always @(posedge clk) flag <= p[7];
endmodule
module barrel(input [15:0] a,input [4:0] n,output [15:0] l,r,s);
  assign l=a<<n;
  assign r=a>>n;
  assign s=$signed(a)>>>n;
endmodule
module aligner(input [15:0] a,input [1:0] mode,output [15:0] l,r,s);
  wire [4:0] distance=mode[1]?5'd17:(mode[0]?5'd4:5'd0);
  barrel u(a,distance,l,r,s);
endmodule
module classify(input [15:0] a,b,output [15:0] y,z,t);
  assign y=(a*b)^(a*b);
  assign z=a<<(b*16'd8);
  assign t=b*16'd3;
endmodule
module shift_one(input [31:0] a,input [4:0] n,output [31:0] y);
  assign y=a>>n;
endmodule
module aligned(input [31:0] a,input sel,output [31:0] y);
  shift_one u(a,sel ? 5'd8 : 5'd0,y);
endmodule

// AXI-style lane selector. The shift distance is a compound expression.
module lane(input [63:0] data, input index, output [63:0] y);
  assign y = data >> ( {63'b0,index} * 32 );
endmodule
module lane_parent(input [63:0] data, input sel, output [63:0] y);
  lane u(data,sel,y);
endmodule
