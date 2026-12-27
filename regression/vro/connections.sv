module source_word(input logic [7:0] data, output logic [7:0] word);
  assign word = data;
endmodule

module joined(input logic [7:0] data, output logic [7:0] result);
  wire high;
  wire [6:0] low;
  source_word child(data, {high, low});
  assign result = {high, low};
endmodule

module choices(input logic en, input logic [7:0] data,
               output logic [7:0] result);
  always_comb begin
    if (en)
      result = data;
  end
endmodule

// When en is low the two wires have independent choices. Each sample
// may also differ from the previous one.
module independent(input logic clk, en, data, output logic a, b, prev, valid);
  always_comb begin
    if (en) a = data;
    if (en) b = data;
  end
  initial valid = 0;
  always_ff @(posedge clk) begin
    prev <= a;
    valid <= !en;
  end
endmodule
