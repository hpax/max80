
module dram_snoop_arbiter #(
   parameter port_count = 1,
   parameter cpu_port = 0,
   parameter bypass_port = 0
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
   localparam idle_probe_cycles = 5;
   wire [port_count:1] requests;
   wire [1:0] priorities[1:port_count];
   wire [24:0] addresses[1:port_count];
   wire [31:0] write_data[1:port_count];
   wire [3:0] byte_enables[1:port_count];
   wire [port_count:1] priority_grant;
   logic [port_count:1] grant;
   wire [port_count:1] high_requests;
   wire high_priority = |high_requests;
   wire [24:0] candidate_addr;
   wire [31:0] candidate_wdata;
   wire [3:0] candidate_wbe;
   wire [31:0] normalized_data[1:port_count];
   wire [3:0] normalized_wbe[1:port_count];
   wire [port_count:1] bypass_grant;
   wire bypass_request = |bypass_grant;
   wire [24:0] bypass_addr;
   wire [31:0] bypass_data;
   wire [3:0] bypass_wbe;

   dram_request_mux #(.port_count(port_count)) bypass_mux (
      .grant(bypass_grant), .addresses(addresses),
      .write_data(write_data), .byte_enables(byte_enables),
      .addr(bypass_addr), .wd(bypass_data), .wstrb(bypass_wbe)
   );

   dram_priority #(.port_count(port_count)) priority_select (
      .requests (requests), .priorities (priorities),
      .rfsh_prio (rfsh_prio), .grant (priority_grant)
   );
   dram_request_mux #(.port_count(port_count)) candidate_mux (
      .grant (priority_grant), .addresses (addresses),
      .write_data (normalized_data), .byte_enables (normalized_wbe),
      .addr (candidate_addr), .wd (candidate_wdata), .wstrb (candidate_wbe)
   );

   reg physical_active;
   reg [port_count:1] physical_port;
   reg physical_dma;
   reg physical_write;
   reg dma_pending;
   reg [port_count:1] dma_port;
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
   wire pending_dma_request = !dma_memory_started ||
			      (probe_done_q && retry_memory);
   wire pending_cpu_request = !probe_done_q && probe_blocked_q &&
			      requests[cpu_port];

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
      grant = priority_grant;
      if (dma_pending) begin
	 grant = '0;
	 // A pending CPU fill/writeback must be allowed to finish before
	 // the cache can answer. No subsequent DMA may overtake this one.
	 // Give an independent probe its bounded idle-cache response time
	 // before servicing CPU traffic which may merely be queued behind DMA.
	 if (pending_dma_request)
	   grant = dma_port;
	 else if (pending_cpu_request)
	   grant[cpu_port] = 1'b1;
      end else if (probe_done_q || response != 0)
	grant = '0;

      // The noncoherent deadline port may overtake a held probe, but not
      // an SDRAM operation already in flight. Its payload stays independent.
      if (bypass_request)
	grant = bypass_grant;
      dstr.req = !physical_active && (bypass_request ||
		 (response == 0 &&
		  (dma_pending ? pending_dma_request || pending_cpu_request :
		   priority_grant[cpu_port] && !probe_done_q)));
      // DMA uses the payload captured for the probe. CPU drain traffic
      // bypasses it, so no live DMA priority/mux path reaches the controller.
      dstr.addr = dma_pending ?
		  (grant[cpu_port] ? addresses[cpu_port] : dma_addr) :
		  addresses[cpu_port];
      if (!grant[cpu_port])
	dstr.addr &= 25'h1fffffc;
      dstr.wd = dma_pending ?
		(grant[cpu_port] ? write_data[cpu_port] : dma_wdata) :
		write_data[cpu_port];
      dstr.wstrb = dma_pending ?
		   (grant[cpu_port] ? byte_enables[cpu_port] : dma_wbe) :
		   byte_enables[cpu_port];
      if (bypass_request) begin
	 dstr.addr = bypass_addr;
	 dstr.wd = bypass_data;
	 dstr.wstrb = bypass_wbe;
      end
      dstr.prio = '0;
      do_rfsh = |rfsh_prio && !dstr.req;
   end

   wire accepted = controller_ready && dstr.req;
   wire physical_done = physical_active && controller_ready;
   // Reserve a final DMA selection while SDRAM finishes its current
   // transaction/refresh, so the registered probe can start in parallel.
   wire initial_dma = |priority_grant && !priority_grant[cpu_port] &&
		      !bypass_request &&
		      controller_initialized && !dma_pending &&
		      !probe_done_q && response == 0;

   genvar i;
   generate for (i = 1; i <= port_count; i++) begin : ports
      assign requests[i] = ustr[i].req;
      assign bypass_grant[i] = i == bypass_port && requests[i] &&
			      priorities[i] >= rfsh_prio;
      assign high_requests[i] = i < cpu_port && i != bypass_port && requests[i];
      assign priorities[i] = ustr[i].prio;
      assign addresses[i] = ustr[i].addr;
      assign write_data[i] = ustr[i].wd;
      assign byte_enables[i] = ustr[i].wstrb;
      assign normalized_data[i] = i != cpu_port && addresses[i][1] ?
				 write_data[i] << 16 : write_data[i];
      assign normalized_wbe[i] = i != cpu_port && addresses[i][1] ?
				byte_enables[i] << 2 : byte_enables[i];
      assign ustr[i].rst_n = dstr.rst_n;
      assign ustr[i].clk = dstr.clk;
      assign ustr[i].start = dstr.start && physical_port[i] &&
			    (!physical_dma || !dma_memory_done);
      assign ustr[i].wrack = dma_pending && dma_port[i] ?
			    |dma_wbe : physical_write;
      assign ustr[i].addr0 = dma_pending && dma_port[i] ?
			    dma_addr[0] : dstr.addr0;
      assign ustr[i].rd = response != 0 && dma_port[i] ?
			 (response == 1 && !dma_addr[1] ? response_data[15:0] :
					  response_data[31:16]) : dstr.rd;
      assign ustr[i].rstrb = dma_pending && dma_port[i] ?
			    (|dma_wbe ? 2'b00 :
			     response == 1 ? 2'b01 :
			     response == 2 ? 2'b10 : 2'b00) :
			    physical_port[i] && !physical_dma ?
			    dstr.rstrb : 2'b00;
      assign ustr[i].done = dma_pending && dma_port[i] ?
			   response == 1 && |dma_wbe :
			   physical_done && physical_port[i] &&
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
	if (!physical_active) begin
	   physical_port <= grant;
	   physical_dma <= !grant[cpu_port] && !bypass_request;
	   physical_write <= bypass_request ? |bypass_wbe :
			     dma_pending ?
			     (grant[cpu_port] ? |byte_enables[cpu_port] : |dma_wbe) :
			     |byte_enables[cpu_port];
	end
	if (accepted) begin
	   physical_active <= 1'b1;
	   if (dma_pending && grant[cpu_port])
	     retry_memory <= 1'b1;
	   else if (dma_pending && !bypass_request)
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
	if (!dma_pending) begin
	   dma_port <= priority_grant;
	   dma_addr <= candidate_addr;
	   dma_wdata <= candidate_wdata;
	   dma_wbe <= candidate_wbe;
	end
	if (!dma_pending)
	  dma_memory_started <= 1'b0;
	else if (accepted && !grant[cpu_port] && !bypass_request)
	  dma_memory_started <= 1'b1;
	if (initial_dma) begin
	   dma_pending <= 1'b1;
	   dma_memory_done <= 1'b0;
	   retry_memory <= 1'b0;
	   probe_request <= 1'b1;
	end
	// Stage the payload independently of the final completion decision.
	// It is consumed only after both the probe and SDRAM have completed.
	if (probe_done_q && response == 0)
	   response_data <= probe_hit ? probe_data :
			    physical_dma && dstr.rstrb[1] ?
			    {dstr.rd, dma_memory_data[15:0]} : dma_memory_data;
	if (dma_pending && (dma_memory_done || (physical_done && physical_dma)) &&
	    probe_done_q && !retry_memory &&
	    (!physical_active || physical_done) && response == 0) begin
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
