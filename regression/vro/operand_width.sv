module operations(input logic [15:0] a, b,
                  output logic [15:0] product, sum, difference);
  assign product = a * b;
  assign sum = a + b;
  assign difference = a - b;
endmodule

module bounded_ops(input logic [2:0] a, input logic [4:0] b,
                   output logic [15:0] p, s, d);
  operations u({13'b0,a}, {11'b0,b}, p, s, d);
endmodule

module signed_ops(input logic signed [2:0] a, input logic signed [4:0] b,
                  output logic signed [15:0] product, sum, difference);
  wire signed [15:0] x = a;
  wire signed [15:0] y = b;
  assign product = x * y;
  assign sum = x + y;
  assign difference = x - y;
endmodule

module guarded_ops(input logic [15:0] a, b, fallback, input logic valid,
                   output logic [15:0] y);
  assign y = valid ? (a < 8 && b < 32 ? a * b : fallback) : a;
endmodule

module inactive_ops(input logic [15:0] a, b, fallback, output logic [15:0] y);
  guarded_ops u(a,b,fallback,1'b0,y);
endmodule

module wrapping_ops(input logic [5:0] a, b, output logic [7:0] y);
  assign y = {2'b0,a} * {2'b0,b};
endmodule

module asymmetric_ops(input logic [15:0] a, input logic [2:0] b,
                      output logic [15:0] y);
  assign y = a + {13'b0,b};
endmodule

module nested_ops(input logic [15:0] a, b, input logic scale,
                  output logic [15:0] y);
  assign y = scale ? a : (a < 8 && b < 32 ? (a * b) + 16'd4 : b);
endmodule

module literal_ops(input logic [15:0] a, output logic [15:0] y);
  assign y = a * 16'd3;
endmodule

// Both sides use exactly the same operands. The true path's proofs
// cannot justify restricting the false path.
module separate_guards(input logic [15:0] a, b, output logic [15:0] y);
  assign y = a < 8 && b < 32 ? a * b : a - b;
endmodule

module sequential_operands(input logic clk, input logic [3:0] x,
                           output logic [15:0] y);
  logic [15:0] phase;
  initial phase = 0;
  always_ff @(posedge clk)
    phase <= phase == 5 ? 0 : phase + 1'b1;
  assign y = phase * {12'b0,x};
endmodule

// Elaborated index arithmetic must never count as a runtime datapath win.
module genvar_indices(input logic [3:0] a, output logic [2:0] y);
  for(genvar i=0; i<3; i++)
    assign y[i] = a[i+1];
endmodule
