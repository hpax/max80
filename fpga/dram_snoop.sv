// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

module dram_snoop_arbiter #(
   parameter port_count = 1,
   parameter cpu_port = 0
) (
   dram_bus.ustr ustr [1:port_count],
   dram_bus.dstr dstr,
   input [1:0] rfsh_prio,
   output logic do_rfsh,
   input controller_ready,
   input controller_initialized,
   input cpu_clk,
   input cpu_clken,
   bus_if.probe_initiator dma,
   output write_busy
);
   localparam index_bits = $clog2(port_count + 1);
   localparam idle_probe_cycles = 5;
   wire [port_count:1] requests;
   wire [1:0] priorities[1:port_count];
   wire [24:0] addresses[1:port_count];
   wire [31:0] write_data[1:port_count];
   wire [3:0] byte_enables[1:port_count];
   logic [index_bits-1:0] selected;
   logic high_priority;

   reg physical_active;
   reg [index_bits-1:0] physical_port;
   reg physical_dma;
   reg physical_write;
   reg dma_pending;
   reg [index_bits-1:0] dma_port;
   reg [24:0] dma_addr;
   reg [31:0] dma_wdata;
   reg [3:0] dma_wbe;
   reg [31:0] dma_memory_data;
   reg dma_memory_done;
   reg dma_memory_started;
   reg retry_memory;
   reg [1:0] response;
   reg [31:0] response_data;
   reg probe_request;
   reg probe_done;
   reg probe_hit;
   reg [31:0] probe_data;
   reg [2:0] probe_wait;
   reg probe_request_q;
   reg probe_prepare_q;
   reg probe_done_q;
   reg probe_blocked;
   reg probe_blocked_q;

   assign dma.a = dma_addr & 25'h1fffffc;
   assign dma.wdata = dma_wdata;
   assign dma.wbe = dma_wbe;
   assign dma.wrq = |dma_wbe;
   assign dma.valid = probe_request_q & ~probe_done;
   assign dma.prepare = probe_prepare_q;
   assign write_busy = dma_pending & |dma_wbe;

   // The clocks are synchronous at 3:1. Requests stay stable until the
   // enabled CPU edge captures the response; the result stays until release.
   always @(negedge dstr.rst_n or posedge cpu_clk)
     if (!dstr.rst_n) begin
	probe_request_q <= 1'b0;
	probe_prepare_q <= 1'b0;
     end else if (cpu_clken) begin
	probe_request_q <= probe_request;
	probe_prepare_q <= dma_pending | high_priority;
     end

   always @(negedge dstr.rst_n or posedge cpu_clk)
     if (!dstr.rst_n) begin
	probe_done <= 1'b0;
	probe_hit <= 1'b0;
	probe_data <= '0;
	probe_wait <= '0;
	probe_blocked <= 1'b0;
     end else if (cpu_clken) begin
	if (!probe_request_q) begin
	  probe_done <= 1'b0;
	  probe_wait <= '0;
	  probe_blocked <= 1'b0;
	end else if (dma.valid && dma.ready) begin
	   probe_done <= 1'b1;
	   probe_hit <= dma.hit;
	   probe_data <= dma.rdata;
	end else if (!probe_done && probe_wait != idle_probe_cycles) begin
	  probe_wait <= 3'(probe_wait + 4'd1);
	  probe_blocked <= probe_wait == idle_probe_cycles - 1;
	end
     end

   // Only these first control samplers cross directly. Payloads are
   // consumed after the registered controls, giving them a settling cycle.
   always @(negedge dstr.rst_n or posedge dstr.clk)
     if (!dstr.rst_n) begin
	probe_done_q <= 1'b0;
	probe_blocked_q <= 1'b0;
     end else begin
	probe_done_q <= probe_done;
	probe_blocked_q <= probe_blocked;
     end

   always_comb begin
      selected = '0;
      high_priority = 1'b0;
      for (int i = 1; i <= port_count; i++) begin
	 if (i < cpu_port && requests[i])
	   high_priority = 1'b1;
	 if (!selected && requests[i] && priorities[i] >= rfsh_prio)
	   selected = index_bits'(i);
      end

      if (dma_pending) begin
	 selected = '0;
	 // A pending CPU fill/writeback must be allowed to finish before
	 // the cache can answer. No subsequent DMA may overtake this one.
	 // Give an independent probe its bounded idle-cache response time
	 // before servicing CPU traffic which may merely be queued behind DMA.
	 if (!dma_memory_started)
	   selected = dma_port;
	 else if (!probe_done_q && probe_blocked_q && requests[cpu_port])
	   selected = index_bits'(cpu_port);
	 else if (probe_done_q && retry_memory)
	   selected = dma_port;
      end else if (probe_done_q || response != 0)
	selected = '0;

      dstr.req = selected != 0 && !physical_active && response == 0;
      dstr.addr = dma_pending && selected == dma_port ?
		  dma_addr : addresses[selected != 0 ? selected : 1];
      dstr.wd = dma_pending && selected == dma_port ?
		dma_wdata : write_data[selected != 0 ? selected : 1];
      dstr.wstrb = dma_pending && selected == dma_port ?
		   dma_wbe : byte_enables[selected != 0 ? selected : 1];
      if (selected != cpu_port) begin
	 if (!dma_pending && dstr.addr[1]) begin
	    dstr.wd = dstr.wd << 16;
	    dstr.wstrb = dstr.wstrb << 2;
	 end
	 dstr.addr = dstr.addr & 25'h1fffffc;
      end
      if (!dstr.wstrb)
	dstr.wd = '0;
      dstr.prio = '0;
      do_rfsh = |rfsh_prio && !dstr.req;
   end

   wire accepted = controller_ready && dstr.req && !do_rfsh;
   wire physical_done = physical_active && controller_ready;
   // Reserve a final DMA selection while SDRAM finishes its current
   // transaction/refresh, so the registered probe can start in parallel.
   wire initial_dma = selected != 0 && selected != cpu_port &&
		      controller_initialized && !dma_pending &&
		      !probe_done_q && response == 0;
   wire [24:0] selected_addr = addresses[selected != 0 ? selected : 1];
   wire [3:0] selected_wbe = byte_enables[selected != 0 ? selected : 1] <<
			      (selected_addr[1] ? 2 : 0);
   wire [31:0] selected_wdata = write_data[selected != 0 ? selected : 1] <<
				(selected_addr[1] ? 16 : 0);

   genvar i;
   generate for (i = 1; i <= port_count; i++) begin : ports
      assign requests[i] = ustr[i].req;
      assign priorities[i] = ustr[i].prio;
      assign addresses[i] = ustr[i].addr;
      assign write_data[i] = ustr[i].wd;
      assign byte_enables[i] = ustr[i].wstrb;
      assign ustr[i].rst_n = dstr.rst_n;
      assign ustr[i].clk = dstr.clk;
      assign ustr[i].start = dstr.start && physical_port == i &&
			    (!physical_dma || !dma_memory_done);
      assign ustr[i].wrack = dma_pending && dma_port == i ?
			    |dma_wbe : physical_write;
      assign ustr[i].addr0 = dma_pending && dma_port == i ?
			    dma_addr[0] : dstr.addr0;
      assign ustr[i].rd = response != 0 && dma_port == i ?
			 (response == 1 && !dma_addr[1] ? response_data[15:0] :
					  response_data[31:16]) : dstr.rd;
      assign ustr[i].rstrb = dma_pending && dma_port == i ?
			    (|dma_wbe ? 2'b00 :
			     response == 1 ? 2'b01 :
			     response == 2 ? 2'b10 : 2'b00) :
			    physical_port == i && !physical_dma ?
			    dstr.rstrb : 2'b00;
      assign ustr[i].done = dma_pending && dma_port == i ?
			   response == 1 && |dma_wbe :
			   physical_done && physical_port == i &&
			   physical_write && !physical_dma;
   end endgenerate

   always @(negedge dstr.rst_n or posedge dstr.clk)
     if (!dstr.rst_n) begin
	physical_active <= 1'b0;
	physical_port <= '0;
	physical_dma <= 1'b0;
	physical_write <= 1'b0;
	dma_pending <= 1'b0;
	dma_port <= '0;
	dma_addr <= '0;
	dma_wdata <= '0;
	dma_wbe <= '0;
	dma_memory_data <= '0;
	dma_memory_done <= 1'b0;
	dma_memory_started <= 1'b0;
	retry_memory <= 1'b0;
	response <= '0;
	response_data <= '0;
	probe_request <= 1'b0;
     end else begin
	if (accepted) begin
	   physical_active <= 1'b1;
	   physical_port <= selected;
	   physical_dma <= selected != cpu_port;
	   physical_write <= |dstr.wstrb;
	   if (selected != cpu_port)
	     dma_memory_started <= 1'b1;
	   if (dma_pending && selected == cpu_port)
	     retry_memory <= 1'b1;
	   else if (dma_pending)
	     retry_memory <= 1'b0;
	end else if (physical_done) begin
	   physical_active <= 1'b0;
	   if (physical_dma)
	     dma_memory_done <= 1'b1;
	end
	if (physical_dma) begin
	   if (dstr.rstrb[0])
	     dma_memory_data[15:0] <= dstr.rd;
	   if (dstr.rstrb[1])
	     dma_memory_data[31:16] <= dstr.rd;
	end
	if (initial_dma) begin
	   dma_pending <= 1'b1;
	   dma_port <= selected;
	   dma_addr <= selected_addr;
	   dma_wdata <= |selected_wbe ? selected_wdata : '0;
	   dma_wbe <= selected_wbe;
	   dma_memory_done <= 1'b0;
	   dma_memory_started <= accepted;
	   retry_memory <= 1'b0;
	   probe_request <= 1'b1;
	end
	if (dma_pending && (dma_memory_done || (physical_done && physical_dma)) &&
	    probe_done_q && !retry_memory &&
	    (!physical_active || physical_done) && response == 0) begin
	   response_data <= probe_hit ? probe_data :
			    physical_dma && dstr.rstrb[1] ?
			    {dstr.rd, dma_memory_data[15:0]} : dma_memory_data;
	   response <= 1;
	end else if (response == 1)
	  response <= 2;
	else if (response == 2) begin
	   response <= 0;
	   dma_pending <= 1'b0;
	   probe_request <= 1'b0;
	end
     end
endmodule
