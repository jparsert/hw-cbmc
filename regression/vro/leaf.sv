module leaf #(parameter W = 8) (
  input logic clk,
  input logic [W-1:0] data,
  output logic [W-1:0] q
);
  always_ff @(posedge clk)
    q <= data;
endmodule
