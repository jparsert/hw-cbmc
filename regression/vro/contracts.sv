module sink(input logic valid, ready, blocked, input logic signed [7:0] delta,
            output logic accept);
  assign accept = valid && ready && !blocked && delta != 0;
endmodule

module controls(input logic start, stall, input logic signed [3:0] offset,
                output logic accept);
  sink u(start && !stall, !stall, stall, {{4{offset[3]}}, offset}, accept);
endmodule

module delayed(input logic clk, output logic accept);
  logic [1:0] count;
  initial count = 0;
  always_ff @(posedge clk) count <= count + 1'b1;
  sink u(count == 3, 1'b1, 1'b0, 8'sd1, accept);
endmodule

// A shared datapath with a multiply mode that needs both enables.
module dual_mode(input logic issue, scale, input logic [7:0] a, b,
                 output logic [7:0] result);
  assign result = issue ? (scale ? a * b : a + b) : b;
endmodule

module modes(input logic issue, scale, input logic [7:0] a, b,
             output logic [7:0] fixed_result, general_result);
  dual_mode restricted(issue, !issue && scale, a, b, fixed_result);
  dual_mode general(issue, scale, a, b, general_result);
endmodule

module handshakes(input logic valid, ready, output logic fire, busy);
  assign fire = ready && valid;
  assign busy = valid || ready;
endmodule

module always_ready_when_valid(input logic request, stall, output logic fire, busy);
  handshakes u(request && !stall, !stall, fire, busy);
endmodule
