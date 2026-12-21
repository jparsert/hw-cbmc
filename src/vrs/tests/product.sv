// Initial synchronous reset. Subsequent reference inputs are unconstrained.
module product(input clk, clear, request);
  reg first = 1;
  always @(posedge clk) first <= 0;
  wire [2:0] a, b;
  wire fa, fb;
  counter ref_free(clk, first || clear, request, a, fa);
  edited opt_free(clk, first || clear, request, b, fb);
  wire guard = ref_free.GUARD;
  reg accepted = 1;
  always @(posedge clk) accepted <= accepted && (first || guard);
  wire same = (a == b) && (fa == fb);
  conditional_eq: assert property (@(posedge clk)
    first || !(accepted && guard) || same);
  unrestricted_eq: assert property (@(posedge clk) first || same);
  useful: cover property (@(posedge clk)
    !first && accepted && guard && a == 3);

  // Concrete controller strategy. Each copy uses only its own feedback.
  wire [2:0] x, y;
  wire fx, fy;
  wire reset_x = first || clear || (request && x == 3);
  wire reset_y = first || clear || (request && y == 3);
  counter ref_parent(clk, reset_x, request, x, fx);
  edited opt_parent(clk, reset_y, request, y, fy);
  parent_guarantee: assert property (@(posedge clk) first || (ref_parent.GUARD));
  composed_eq: assert property (@(posedge clk) first || (x == y && fx == fy));
  reg restarted = 0;
  always @(posedge clk) restarted <= !first && !clear && request && x == 3;
  service: cover property (@(posedge clk) restarted && x == 0 && request && !clear);
endmodule
