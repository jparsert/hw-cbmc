module fifo(input clk, reset, push, pop, input [1:0] din,
            output [1:0] dout, output empty, full);
  reg [1:0] mem [0:7];
  reg [2:0] rd;
  reg [2:0] wr;
  reg [3:0] count;
  assign empty = count == 0;
  assign full = count == 8;
  assign dout = empty ? 0 : mem[rd];
  wire put = push && !full;
  wire take = pop && !empty;
  always @(posedge clk) begin
    if (reset) begin
      rd <= 0;
      wr <= 0;
      count <= 0;
    end else begin
      if (put) begin
        mem[wr] <= din;
        wr <= wr + 1'b1;
      end
      if (take) rd <= rd + 1'b1;
      if (put && !take) count <= count + 1'b1;
      if (take && !put) count <= count - 1'b1;
    end
  end
endmodule
