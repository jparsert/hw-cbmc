module controller(input clk, reset, send, receive, input [1:0] data,
                  output [1:0] out, output empty, full);
  reg [1:0] level;
  wire pop = receive && !empty;
  wire push = send && (level < 2 || pop);
  always @(posedge clk) begin
    if (reset) level <= 0;
    else if (push && !pop) level <= level + 1'b1;
    else if (!push && pop) level <= level - 1'b1;
  end
  fifo dut(clk, reset, push, pop, data, out, empty, full);
endmodule
