module datapath(input logic clk, input logic [31:0] a, b, c,
                output logic [31:0] q);
  wire [31:0] product = a * b;
  initial q = 0;
  always_ff @(posedge clk)
    q <= product + c;
endmodule

module bounded(input logic clk, input logic [3:0] x, y, z,
               output logic [31:0] result);
  datapath dut(clk, {28'b0,x}, {28'b0,y}, {28'b0,z}, result);
endmodule

module unrestricted(input logic clk, input logic [31:0] x, y, z,
                    output logic [31:0] result);
  datapath dut(clk, x, y, z, result);
endmodule

// Requires more than half of the 16-bit adder. A wider trial must succeed.
module adaptive(input logic [8:0] a, b, output logic [15:0] sum);
  assign sum = {7'b0,a} + {7'b0,b};
endmodule

module difference(input logic signed [3:0] a, b,
                  output logic signed [15:0] diff);
  assign diff = a - b;
endmodule

module autonomous(input logic clk, output logic [1:0] count);
  initial count = 0;
  always_ff @(posedge clk)
    count <= count + 1'b1;
endmodule

module guarded(input logic clk, input logic enabled, input logic [7:0] a, b,
               output logic [31:0] q);
  initial q = 0;
  always_ff @(posedge clk)
    if(enabled)
      q <= {24'b0,a} + {24'b0,b};
endmodule

module seeded(input logic clk, output logic [15:0] count);
  initial count = 1024;
  always_ff @(posedge clk)
    count <= 0;
endmodule

module parallel_paths(input logic [3:0] a, b,
                      input logic [31:0] p, q,
                      output logic [31:0] small_sum, product);
  assign small_sum = {28'b0, a} + {28'b0, b};
  assign product = p * q;
endmodule

module sum_leaf(input logic [15:0] x, y, output logic [15:0] result);
  assign result = x + y;
endmodule

module sum_parent(input logic [15:0] x, y, output logic [15:0] result);
  sum_leaf dut(x, y, result);
endmodule

module siblings(input logic [3:0] a, b, input logic [15:0] x, y,
                output logic [15:0] small_result, full_result);
  sum_parent u({12'b0,a}, {12'b0,b}, small_result);
  sum_parent u2(x, y, full_result);
endmodule

// State 2 has no predecessor. It refutes the step at k=1 only.
module twostep(input logic clk, output logic [1:0] state);
  initial state = 0;
  always_ff @(posedge clk)
    state <= state == 2 ? 3 : 0;
endmodule
