// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module dram_snoop_test #(parameter cpu_phase = 0, bypass_abc = 1'b0);
   bit clk, cpu_clk, rst_n;
   always #5 clk = ~clk;
   initial begin
      #cpu_phase;
      forever #15 cpu_clk = ~cpu_clk;
   end
   bit clken = 1'b1;
   dram_bus ports[1:4]();
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   bit [24:0] address[4];
   bit [31:0] wdata[4];
   bit [3:0] wbe[4];
   bit valid[4];
   wire [31:0] rdata[4];
   wire ready[4];
   for (genvar i = 0; i < 4; i++) begin : agents
      localparam width = i == 0 ? 8 : 32;
      wire [width-1:0] rd;
      assign rdata[i] = 32'(rd);
      dram_port #(.width(width)) port (
	 .bus (ports[i+1]), .prio (i == 0 ? 2'd3 : 2'd1),
	 .addr (address[i]), .rd (rd), .valid (valid[i]),
	 .ready (ready[i]), .wd (wdata[i][width-1:0]),
	 .wstrb (wbe[i][width/8-1:0])
      );
   end

   wire [15:0] sr_dq;
   wire sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n;
   wire [1:0] sr_dqm;
   wire write_busy;
   sdram #(.port1_count(4), .cpu_port(3), .bypass_port(bypass_abc ? 1 : 0),
	   .WITH_DMA_SNOOP(1'b1)) controller (
      .rst_n (rst_n), .clk (clk), .init_tmr (rst_n), .rfsh_tmr (1'b0),
      .port1 (ports), .dma (dma), .cpu_clk (cpu_clk), .cpu_clken (clken),
      .sr_cs_n (sr_cs_n), .sr_ras_n (sr_ras_n),
      .sr_cas_n (sr_cas_n), .sr_we_n (sr_we_n), .sr_dqm (sr_dqm),
      .sr_ba (), .sr_a (), .sr_dq (sr_dq),
      .dirty_pg (), .dirty_stb (), .write_addr (), .write_stb (),
      .write_busy (write_busy)
   );

   bit [31:0] memory[256];
   bit upper_write;
   assign sr_dq = controller.dram_d_en ? 16'hzzzz :
		  (controller.op_cycle <= 7) != controller.addr[1] ?
		  memory[controller.addr[9:2]][15:0] :
		  memory[controller.addr[9:2]][31:16];
   int physical_transactions, probes;
   always @(posedge clk)
     if (rst_n && controller.p1.start)
       physical_transactions++;
   always @(negedge clk)
     if (rst_n) begin
	if (upper_write) begin
	   for (int i = 0; i < 2; i++)
	     if (!sr_dqm[i])
	       memory[controller.addr[9:2]]
		     [(controller.addr[1] ? 0 : 16)+i*8 +: 8] = sr_dq[i*8 +: 8];
	   upper_write = 1'b0;
	end else if ({sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n} == 4'b0100) begin
	   for (int i = 0; i < 2; i++)
	     if (!sr_dqm[i])
	       memory[controller.addr[9:2]]
		     [(controller.addr[1] ? 16 : 0)+i*8 +: 8] = sr_dq[i*8 +: 8];
	   upper_write = 1'b1;
	end
     end

   bit hit, probe_ready;
   bit [31:0] cache_data = 32'h12345678;
   int delay_cycles = 2;
   int probe_cycles;
   bit probe_started;
   bit require_cpu;
   bit cpu_completed;
   assign dma.ready = probe_ready;
   assign dma.hit = hit;
   assign dma.rdata = cache_data;
   bit [24:0] probe_address;
   logic [31:0] probe_wdata;
   bit [3:0] probe_wbe;
   bit probe_wrq;
   time request_time, result_time;
   always @(posedge clk) begin
      if (rst_n && controller.coherent.arbiter.initial_dma)
	request_time = $time;
      if (rst_n && controller.coherent.arbiter.accepted &&
	  !controller.coherent.arbiter.grant[3] &&
	  !(bypass_abc && controller.coherent.arbiter.grant[1])) begin
	assert (controller.coherent.arbiter.dma_pending &&
		$time - request_time >= 10)
	  else $fatal(1, "Physical DMA bypassed its payload register stage");
	assert (controller.p1.addr == (controller.coherent.arbiter.dma_addr &
				      25'h1fffffc) &&
		controller.p1.wd === controller.coherent.arbiter.dma_wdata &&
		controller.p1.wstrb == controller.coherent.arbiter.dma_wbe)
	  else $fatal(1, "Physical DMA did not use the held probe payload");
      end
      if (rst_n && controller.coherent.arbiter.response == 0 &&
	  controller.coherent.arbiter.probe_done_q)
	assert ($time - result_time >= 20)
	  else $fatal(1, "Probe result did not get two SDRAM periods");
   end
   always @(posedge cpu_clk)
     if (!rst_n) begin
	probe_ready <= 1'b0;
	probe_started <= 1'b0;
	probe_cycles <= 0;
     end else if (clken) begin
	if (dma.valid)
	  assert ($time - request_time >= 40)
	    else $fatal(1, "Probe payload did not get four SDRAM periods");
	if (dma.valid && dma.ready)
	  result_time = $time;
	probe_ready <= 1'b0;
	if (!dma.valid) begin
	   probe_started <= 1'b0;
	   probe_cycles <= 0;
	end else if (!probe_started) begin
	   probe_started <= 1'b1;
	   probe_address <= dma.a;
	   probe_wdata <= dma.wdata;
	   probe_wbe <= dma.wbe;
	   probe_wrq <= dma.wrq;
	   probes++;
	end else begin
	   assert (dma.a == probe_address && dma.wdata === probe_wdata &&
		   dma.wbe == probe_wbe && dma.wrq == probe_wrq)
	     else $fatal(1, "Snoop controls changed: %h/%h %h/%h %b/%b %b/%b",
			 dma.a, probe_address, dma.wdata, probe_wdata,
			 dma.wbe, probe_wbe, dma.wrq, probe_wrq);
	   probe_cycles <= probe_cycles + 1;
	   if (probe_cycles >= delay_cycles && (!require_cpu || cpu_completed))
	     probe_ready <= 1'b1;
	end
     end

   task automatic transaction(input int port, input bit [24:0] addr,
			      input bit [31:0] data, input bit [3:0] lanes,
			      input bit [31:0] expected);
      @(negedge clk);
      address[port] = addr;
      wdata[port] = data;
      wbe[port] = lanes;
      valid[port] = 1'b1;
      wait (ready[port]);
      #1;
      if (!lanes)
	assert (rdata[port] === expected)
	  else $fatal(1, "Port %0d read %h expected %h", port, rdata[port], expected);
      if (port != 2 && !(bypass_abc && port == 0))
	assert (controller.coherent.arbiter.probe_done)
	  else $fatal(1, "DMA completed before a probe");
      @(negedge clk);
      valid[port] = 1'b0;
      wait (!ready[port]);
      repeat (6) @(negedge clk);
   endtask

   initial begin
      #200000;
      $fatal(1, "DMA snoop test timed out: probes=%0d pending=%b started=%b retry=%b done=%b/%b request=%b/%b response=%d",
	     probes, controller.coherent.arbiter.dma_pending,
	     controller.coherent.arbiter.dma_memory_started,
	     controller.coherent.arbiter.retry_memory,
	     controller.coherent.arbiter.probe_done,
	     controller.coherent.arbiter.probe_done_q,
	     controller.coherent.arbiter.probe_request,
	     controller.coherent.arbiter.probe_request_q,
	     controller.coherent.arbiter.response);
   end
   initial begin
      memory[16] = 32'h89abcdef;
      repeat (3) @(negedge clk);
      rst_n = 1'b1;
      if (bypass_abc) begin
	 wait (controller.controller_ready);
	 delay_cycles = 20;
	 memory[17] = 32'h12345678;
	 for (int mode = 0; mode < 3; mode++) begin
	    hit = mode == 1;
	    fork
	       transaction(1, 25'h40, 32'hdeadbeef,
			   mode == 2 ? 4'b1111 : 4'b0000,
			   mode == 1 ? cache_data : memory[16]);
	       begin
		  wait (dma.valid);
		  transaction(0, 25'h44, 0, 0, 32'h78);
		  transaction(0, 25'h45, 32'ha5, 4'b1, 0);
		  transaction(0, 25'h46, 32'hc3, 4'b1, 0);
		  transaction(0, 25'h47, 0, 0, 32'h12);
	       end
	    join
	    assert (memory[17] == 32'h12c3a578)
	      else $fatal(1, "ABC byte writes corrupted by pending DMA");
	    memory[17] = 32'h12345678;
	 end
	 assert (probes == 3 && memory[16] == 32'hdeadbeef)
	   else $fatal(1, "ABC snooped or interfered with DMA completion");
	 $display("ABC bypass checks passed: pending DMA hits/misses/writes and byte lanes");
	 $finish;
      end
      valid[0] = 1'b1;
      repeat (3) @(negedge clk);
      assert (dma.prepare && !dma.valid)
	else $fatal(1, "High-priority preparation did not precede the address");
      valid[0] = 1'b0;
      repeat (2) @(negedge cpu_clk);
      assert (!dma.prepare && !dma.valid && probes == 0)
	else $fatal(1, "Withdrawn preparation issued a speculative snoop");
      wait (controller.controller_ready);

      transaction(1, 25'h40, 0, 0, 32'h89abcdef);
      hit = 1'b1;
      transaction(1, 25'h40, 0, 0, cache_data);
      transaction(0, 25'h41, 0, 0, 32'h56);
      transaction(0, 25'h42, 0, 0, 32'h34);
      transaction(0, 25'h43, 0, 0, 32'h12);
      assert (probe_address == 25'h40)
	else $fatal(1, "Byte read probe was not word aligned");

      transaction(0, 25'h41, 32'ha5, 4'b1, 0);
      assert (probe_wbe == 4'b0010 && probe_wdata[15:8] == 8'ha5 &&
	      memory[16] == 32'h89aba5ef)
	else $fatal(1, "Byte write probe or SDRAM byte enables incorrect");
      transaction(0, 25'h42, 32'hc3, 4'b1, 0);
      assert (probe_wbe == 4'b0100 && probe_wdata[23:16] == 8'hc3 &&
	      memory[16] == 32'h89c3a5ef)
	else $fatal(1, "Upper-halfword byte write shifted incorrectly");
      transaction(0, 25'h43, 32'h89, 4'b1, 0);
      transaction(1, 25'h40, 32'h76543210, 4'b0101, 0);
      assert (memory[16] == 32'h8954a510)
	else $fatal(1, "Partial DMA write failed");

      hit = 1'b0;
      delay_cycles = 12;
      fork
	 transaction(1, 25'h40, 0, 0, memory[16]);
	 begin
	    wait (dma.valid);
	    repeat (15) @(negedge clk);
	    assert (!ready[1])
	      else $fatal(1, "SDRAM response exposed before delayed snoop");
	 end
      join

      // A dirty CPU victim can disappear before a delayed snoop misses.
      // The first speculative memory result must then be retried.
      require_cpu = 1'b1;
      cpu_completed = 1'b0;
      delay_cycles = 2;
      fork
	 transaction(1, 25'h40, 0, 0, 32'hfeedface);
	 begin
	    wait (dma.valid);
	    transaction(2, 25'h40, 32'hfeedface, 4'b1111, 0);
	    cpu_completed = 1'b1;
	 end
      join

      cpu_completed = 1'b0;
      fork
	 transaction(1, 25'h40, 32'hdeadbeef, 4'b1111, 0);
	 begin
	    wait (dma.valid);
	    assert (write_busy)
	      else $fatal(1, "Pending DMA write missing from FENCE busy");
	    transaction(2, 25'h40, 32'hbad0cafe, 4'b1111, 0);
	    cpu_completed = 1'b1;
	 end
      join
      assert (memory[16] == 32'hdeadbeef)
	else $fatal(1, "Earlier CPU writeback overwrote a DMA write");
      require_cpu = 1'b0;

      fork
	 transaction(1, 25'h40, 0, 0, 32'hdeadbeef);
	 begin
	    wait (dma.valid);
	    @(negedge cpu_clk);
	    clken = 1'b0;
	    repeat (20) @(negedge clk);
	    assert (!ready[1] && dma.valid)
	      else $fatal(1, "Disabled CPU clock accepted a snoop");
	    clken = 1'b1;
	 end
      join

      memory[17] = 32'h01234567;
      fork
	 transaction(0, 25'h44, 0, 0, 32'h67);
	 transaction(3, 25'h40, 0, 0, 32'hdeadbeef);
	 begin
	    wait (dma.valid);
	    assert (dma.a == 25'h44 && dma.prepare)
	      else $fatal(1, "DMA priority order or preparation incorrect");
	 end
      join
      assert (probes == 15 && physical_transactions == 19)
	else $fatal(1, "Unexpected probes %0d or memory operations %0d",
		    probes, physical_transactions);
      $display("DMA snoop checks passed: hits, misses, byte writes, delayed probes, CPU drain/retry and clock enable");
      $finish;
   end
endmodule
