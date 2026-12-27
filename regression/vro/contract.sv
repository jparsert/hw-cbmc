module contract(input logic a, output logic y);
  assign y = a;
  assume property (a);
endmodule
