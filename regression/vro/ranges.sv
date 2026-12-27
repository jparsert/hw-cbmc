// The full-width bypass prevents unconditional result narrowing.
module conditional(input logic take, input logic [15:0] a, b, bypass,
                   output logic [15:0] y);
  assign y = take ? a + b : bypass;
endmodule

module guarded_range(input logic [15:0] a, b, bypass, output logic [15:0] y);
  conditional u(a < 16 && b < 16, a, b, bypass, y);
endmodule

module inactive_range(input logic [15:0] a, b, bypass, output logic [15:0] y);
  conditional u(1'b0, a, b, bypass, y);
endmodule

module repeated(input logic [3:0] a, b, output logic [15:0] x, y);
  assign x = {12'b0,a} + {12'b0,b};
  assign y = {12'b0,a} + {12'b0,b};
endmodule

module sequential_range(input logic clk, output logic [7:0] count);
  initial count = 0;
  always_ff @(posedge clk)
    count <= count == 7 ? 0 : count + 1;
endmodule
