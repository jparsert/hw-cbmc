// Inputs are independent except for the value on the active subtraction path.
module adjust(input logic active, increase, input logic [7:0] base, step,
              output logic [7:0] result);
  assign result = active ? (increase ? step + base : base - step) : base;
endmodule

module guarded_steps(input logic run, up, input logic [7:0] x, amount,
                     output logic [7:0] restricted_result, free_result);
  adjust restricted(run, up, x, run && !up ? 8'd7 : amount, restricted_result);
  adjust unrestricted(run, up, x, amount, free_result);
endmodule

// Never exercise the subtraction branch. No operand value can be learned.
module no_sub(input logic run, input logic [7:0] x, amount,
              output logic [7:0] result);
  adjust u(run, 1'b1, x, amount, result);
endmodule

// The initial prefix uses a fixed step, but a later step can differ.
module varying_step(input logic clk, run, up, input logic [7:0] x, amount,
                    output logic [7:0] result);
  logic [1:0] count;
  initial count = 0;
  always_ff @(posedge clk) count <= count + 1'b1;
  adjust u(run, up, x, count == 3 ? amount : 8'd7, result);
endmodule

// Activation only after two transitions. Preserve signed arithmetic and
// exercise a register update instead of a combinational definition.
module running(input logic clk, active, subtract, input logic signed [7:0] step,
               output logic signed [7:0] sum);
  initial sum = 0;
  always_ff @(posedge clk)
    if(active)
      sum <= subtract ? sum - step : sum + step;
endmodule

module late_activation(input logic clk, subtract, input logic signed [7:0] x,
                       output logic signed [7:0] sum);
  logic [1:0] count;
  initial count = 0;
  always_ff @(posedge clk) count <= count + 1'b1;
  running u(clk, count == 2, subtract, count == 2 && subtract ? -8'sd5 : x, sum);
endmodule

// A variable unsigned decrement fits in three bits only on its active path.
// Negating seven needs an extra sign bit before widening the step.
module limited_step(input logic run, up, input logic [7:0] x, amount,
                    output logic [7:0] result);
  adjust u(run, up, x, run && !up ? {5'b0, amount[2:0]} : amount, result);
endmodule
