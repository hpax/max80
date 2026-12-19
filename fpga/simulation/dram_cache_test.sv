// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module dram_cache_test;
   import myriscv_types::*;
   bit clk, cpu_clk, rst_n;
   always #5 clk = ~clk;
   always #15 cpu_clk = ~cpu_clk;
   dram_bus ports[1:3]();
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   bus_if #(.writeable(1'b1), .cache_ops(1'b1), .posted(1'b1)) dbus();
   bus_if #(.address_bits(25), .writeable(1'b1), .posted(1'b1),
	    .snoop(1'b1)) mem();
   bit cpu_wrq;
   bit [31:0] cpu_wdata;
   bit [3:0] cpu_wbe;
   cbo_t cpu_cbo;
   assign dbus.wrq = cpu_wrq;
   assign dbus.wdata = cpu_wdata;
   assign dbus.wbe = cpu_wbe;
   assign dbus.cbo = cpu_cbo;
   dcache_real #(.ram_size_bits(25), .size_bits(4), .WITH_DMA_SNOOP(1'b1))
   cache (
      .rst_n (rst_n), .clk (cpu_clk), .clken (1'b1),
      .dbus (dbus), .dmem (mem), .dma (dma),
      .lookup_a_i ('0), .lookup_valid_i (1'b0), .lookup_hold_i (1'b0),
      .lookup_cbo_i ('0), .lookup_wrq_i (1'b0)
   );

   bit dma_valid;
   bit [24:0] dma_address;
   bit [31:0] dma_wdata;
   bit [3:0] dma_wbe;
   wire [31:0] dma_rdata;
   wire dma_ready;
   bit abc_valid;
   bit [24:0] abc_address;
   bit [7:0] abc_data;
   bit abc_write;
   wire [7:0] abc_read;
   wire abc_ready;
   dram_port #(.width(8)) abc_port (
      .bus(ports[3]), .prio(2'd3), .addr(abc_address),
      .wd(abc_data), .wstrb(abc_write), .valid(abc_valid),
      .rd(abc_read), .ready(abc_ready)
   );
   dram_port port (
      .bus (ports[1]), .prio (2'd3),
      .addr (dma_address), .wd (dma_wdata), .wstrb (dma_wbe),
      .valid (dma_valid), .rd (dma_rdata), .ready (dma_ready)
   );
   wire [24:0] write_addr;
   wire write_stb, write_busy;
   max80_mem_bus bridge (
      .rst_n (rst_n), .clk (cpu_clk), .clken (1'b1),
      .mem (mem), .dram (ports[2]), .write_addr (write_addr),
      .write_stb (write_stb), .write_busy (write_busy)
   );
   wire [15:0] sr_dq;
   wire sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n;
   wire [1:0] sr_dqm;
   sdram #(.port1_count(3), .cpu_port(2), .bypass_port(3),
	   .WITH_DMA_SNOOP(1'b1)) controller (
      .rst_n (rst_n), .clk (clk), .init_tmr (rst_n), .rfsh_tmr (1'b0),
      .port1 (ports), .dma (dma), .cpu_clk (cpu_clk), .cpu_clken (1'b1),
      .sr_cs_n (sr_cs_n), .sr_ras_n (sr_ras_n),
      .sr_cas_n (sr_cas_n), .sr_we_n (sr_we_n), .sr_dqm (sr_dqm),
      .sr_ba (), .sr_a (), .sr_dq (sr_dq),
      .dirty_pg (), .dirty_stb (), .write_addr (write_addr),
      .write_stb (write_stb), .write_busy (write_busy)
   );
   bit [31:0] memory[256];
   bit upper_write;
   assign sr_dq = controller.dram_d_en ? 16'hzzzz :
		  (controller.op_cycle <= 7) != controller.addr[1] ?
		  memory[controller.addr[9:2]][15:0] :
		  memory[controller.addr[9:2]][31:16];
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

   task automatic cpu(input bit wrq, input bit [31:0] addr,
		      input bit [31:0] data, input bit [3:0] lanes,
		      input cbo_t cbo, input bit [31:0] expected);
      @(negedge cpu_clk);
      dbus.a = addr;
      dbus.valid = 1'b1;
      cpu_wrq = wrq;
      cpu_wdata = data;
      cpu_wbe = lanes;
      cpu_cbo = cbo;
      do @(negedge cpu_clk); while (!dbus.ready);
      if (!wrq && cbo == CBO_NONE)
	assert (dbus.rdata === expected)
	  else $fatal(1, "CPU read %h expected %h", dbus.rdata, expected);
      @(posedge cpu_clk);
      @(negedge cpu_clk);
      dbus.valid = 1'b0;
      wait (!dbus.busy);
      repeat (2) @(negedge cpu_clk);
   endtask

   task automatic abc_transfer(input bit wrq, input bit [24:0] addr,
			       input bit [7:0] data, input bit [7:0] expected);
      @(negedge clk);
      abc_address = addr;
      abc_data = data;
      abc_write = wrq;
      abc_valid = 1;
      wait (abc_ready);
      if (!wrq)
	assert (abc_read === expected)
	  else $fatal(1, "ABC byte read %h expected %h", abc_read, expected);
      @(negedge clk);
      abc_valid = 0;
      wait (!abc_ready);
      repeat (6) @(negedge clk);
   endtask

   task automatic transfer(input bit [24:0] addr, input bit [31:0] data,
			   input bit [3:0] lanes, input bit [31:0] expected);
      @(negedge clk);
      dma_address = addr;
      dma_wdata = data;
      dma_wbe = lanes;
      dma_valid = 1'b1;
      wait (dma_ready);
      #1;
      if (!lanes)
	assert (dma_rdata === expected)
	  else $fatal(1, "DMA read %h expected %h", dma_rdata, expected);
      @(negedge clk);
      dma_valid = 1'b0;
      wait (!dma_ready);
      repeat (6) @(negedge clk);
   endtask

   initial begin
      #200000;
      $fatal(1, "Real cache/SDRAM coherency test timed out");
   end
   initial begin
      dbus.a = '0;
      dbus.valid = 1'b0;
      memory[16] = 32'h89abcdef;
      memory[32] = 32'h76543210;
      repeat (3) @(negedge clk);
      rst_n = 1'b1;
      wait (controller.controller_ready);
      cpu(1, 32'h40000040, 32'h11223344, 4'b0101, CBO_NONE, 0);
      assert (memory[16] == 32'h89abcdef)
	else $fatal(1, "CPU store unexpectedly wrote through");
      transfer(25'h40, 0, 0, 32'h8922cd44);
      transfer(25'h40, 32'h00007700, 4'b0010, 0);
      cpu(0, 32'h40000040, 0, 0, CBO_NONE, 32'h89227744);
      assert (memory[16] == 32'h89ab77ef)
	else $fatal(1, "DMA write missing from SDRAM");
      cpu(0, 32'h40000040, 0, 0, CBO_CLEAN, 0);
      assert (memory[16] == 32'h89227744)
	else $fatal(1, "CPU writeback overwrote a clean byte modified by DMA");

      cpu(1, 32'h40000040, 32'hfeedface, 4'b1111, CBO_NONE, 0);
      fork
	 cpu(0, 32'h40000080, 0, 0, CBO_NONE, 32'h76543210);
	 begin
	    wait (mem.valid && mem.wrq);
	    transfer(25'h40, 0, 0, 32'hfeedface);
	 end
      join
      transfer(25'h80, 32'hcafebabe, 4'b1111, 0);
      cpu(0, 32'h40000080, 0, 0, CBO_NONE, 32'hcafebabe);
      transfer(25'h40, 0, 0, 32'hfeedface);
      cpu(1, 32'h40000040, 32'h12345678, 4'b1111, CBO_NONE, 0);
      cpu(0, 32'h40000040, 0, 0, CBO_FLUSH, 0);
      abc_transfer(0, 25'h41, 0, 8'h56);
      abc_transfer(1, 25'h42, 8'ha5, 0);
      cpu(0, 32'h40000040, 0, 0, CBO_INVAL, 0);
      cpu(0, 32'h40000040, 0, 0, CBO_NONE, 32'h12a55678);
      assert (memory[16] == 32'h12a55678)
	else $fatal(1, "ABC write byte enables or cache maintenance failed");
      assert (!mem.busy && !dbus.busy)
	else $fatal(1, "FENCE busy did not drain");
      $display("Real data-cache/SDRAM checks passed: dirty read hits, partial writes, byte dirtiness, eviction ordering, ABC maintenance and busy");
      $finish;
   end
endmodule
