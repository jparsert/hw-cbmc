module pipeline(input logic clk, input logic d, output logic q);
  logic hidden;
  initial begin
    hidden = 0;
    q = 0;
  end
  always_ff @(posedge clk) begin
    hidden <= d;
    q <= hidden;
  end
endmodule
