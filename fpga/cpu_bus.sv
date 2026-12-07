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
   assign io.busy = io.valid & ~io.ready;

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

module max80_mem_bus #(parameter sdram_cycles = 3) (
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
   reg request_q;
   reg [24:0] request_addr_q;
   reg [31:0] request_data_q;
   reg [3:0] request_wstrb_q;

   // Cross the stable request before the SDRAM arbiter's decode/mux.
   always @(negedge rst_n or posedge dram.clk)
     if (~rst_n)
       request_q <= 1'b0;
     else begin
	request_q <= mem.valid & ~mem.ready & ~empty_write;
	request_addr_q <= mem.a;
	request_data_q <= mem.wdata;
	request_wstrb_q <= mem.wbe & {4{mem.wrq}};
     end

   dram_port #(32) port (
      .bus (dram),
      .prio (2'd1),
      .addr (request_addr_q),
      .rd (rdata),
      .valid (request_q & ~mem.ready),
      .ready (ready),
      .wd (request_data_q),
      .wstrb (request_wstrb_q)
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
   reg [sdram_cycles:0] write_stb_q;
   reg write_busy_q;

   // Standard SDRAM transactions are separated by at least eleven
   // dram.clk cycles. Delay the notification, then stretch it across
   // exactly one CPU period; the latched address has two DRAM cycles
   // to settle before the CPU can consume it.
   always @(negedge rst_n or posedge dram.clk)
     if (~rst_n) begin
	write_addr_q <= '0;
	write_stb_q <= '0;
	write_busy_q <= 1'b0;
     end else begin
	if (write_stb)
	  write_addr_q <= write_addr;
	write_stb_q <= {write_stb_q[sdram_cycles-1:0], write_stb};
	write_busy_q <= write_busy;
     end

   wire snoop_valid = |write_stb_q[sdram_cycles:1];
   wire [24:0] snoop_addr = write_addr_q;
   reg cpu_busy_q;
   always @(negedge rst_n or posedge clk)
     if (~rst_n)
       cpu_busy_q <= 1'b0;
     else
       cpu_busy_q <= write_busy | write_busy_q;
   assign mem.busy = cpu_busy_q | write_busy |
		     (mem.valid & ~mem.ready);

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
	snoop_pending <= (snoop_pending & read_ready) |
			 (snoop_valid & (read_ready | snoop_pending));
	if (snoop_valid)
	  snoop_addr_q <= snoop_addr;
     end
endmodule

// Source pulses must span at least one destination clock period, with
// at least one destination clock period between pulses.
module max80_clock_strobe #(parameter width = 31) (
   input rst_n,
   input clk,
   input [width-1:0] source,
   output reg [width-1:0] strobe
);
   reg [width-1:0] source_q;
   always @(negedge rst_n or posedge clk)
     if (~rst_n) begin
	source_q <= '0;
	strobe <= '0;
     end else begin
	source_q <= source;
	strobe <= source & ~source_q;
     end
endmodule
