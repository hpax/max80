// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

module max80_io_bus (
   input rst_n,
   input clk,
   input clken,
   bus_if.target io,
   output valid,
   output [31:0] addr,
   output [31:0] wdata,
   output [3:0] wstrb,
   input [31:0] rdata,
   input wait_n
);
   wire request = clken & io.valid & ~io.ready;
   wire empty_write = io.wrq & ~|io.wbe;
   assign valid = request & ~empty_write;
   assign addr = io.a;
   assign wdata = io.wdata;
   assign wstrb = io.wbe & {4{valid & io.wrq}};

   always @(negedge rst_n or posedge clk)
     if (~rst_n) begin
	io.ready <= 1'b0;
	io.rdata <= '0;
     end else if (clken) begin
	io.ready <= request & (empty_write | wait_n);
	if (valid)
	  io.rdata <= rdata;
     end
endmodule

module max80_mem_bus (
   input rst_n,
   input clk,
   input clken,
   bus_if.memory_target mem,
   dram_bus.dstr dram,
   input [24:0] write_addr,
   input write_stb,
   input write_busy
);
   wire [31:0] rdata;
   wire ready;
   wire empty_write = mem.wrq & ~|mem.wbe;

   dram_port #(32) port (
      .bus (dram),
      .prio (2'd1),
      .addr (mem.a),
      .rd (rdata),
      .valid (mem.valid & ~mem.ready & ~empty_write),
      .ready (ready),
      .wd (mem.wdata),
      .wstrb (mem.wbe & {4{mem.wrq}})
   );

   assign mem.rdata = rdata;

   // Keep the existing SDRAM-to-CPU multicycle read path and drop valid
   // at the DRAM port while acknowledging, even for back-to-back requests.
   always @(negedge rst_n or posedge clk)
     if (~rst_n)
       mem.ready <= 1'b0;
     else if (mem.ready) begin
	if (clken)
	  mem.ready <= 1'b0;
     end else
       mem.ready <= (ready | empty_write) & mem.valid;

   reg [24:0] write_addr_q;
   reg write_stb_q;
   reg write_busy_q;

   // dram.clk is exactly twice clk. Cover both half-cycles so a write
   // notification cannot fall between CPU clock edges.
   always @(negedge rst_n or posedge dram.clk)
     if (~rst_n) begin
	write_addr_q <= '0;
	write_stb_q <= 1'b0;
	write_busy_q <= 1'b0;
     end else begin
	write_addr_q <= write_addr;
	write_stb_q <= write_stb;
	write_busy_q <= write_busy;
     end

   wire snoop_valid = write_stb | write_stb_q;
   wire [24:0] snoop_addr = write_stb ? write_addr : write_addr_q;
   assign mem.busy = write_busy | write_busy_q;

   reg snoop_pending;
   reg [24:0] snoop_addr_q;
   wire read_ready = mem.valid & mem.ready & ~mem.wrq;

   // The icache uses a_in for fills as well as invalidations. If a DMA
   // write overlaps a read response, deliver its invalidation afterwards.
   assign mem.a_in = read_ready ? mem.a :
		     snoop_pending ? snoop_addr_q : snoop_addr;
   assign mem.inval = ~read_ready & (snoop_pending | snoop_valid);

   always @(negedge rst_n or posedge clk)
     if (~rst_n) begin
	snoop_pending <= 1'b0;
	snoop_addr_q <= '0;
     end else begin
	snoop_pending <= snoop_valid & (read_ready | snoop_pending);
	if (snoop_valid)
	  snoop_addr_q <= snoop_addr;
     end
endmodule
