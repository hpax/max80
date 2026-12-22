// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ps/1ps

module esp_test #(parameter spi_half_ps = 25000, cpu_phase = 0,
		 sd_gap_ps = 100000, boundary_only = 1'b0);
   import myriscv_types::*;
   bit clk, cpu_clk, rst_n;
   always #2976 clk = ~clk;
   initial begin
      #cpu_phase;
      forever #8928 cpu_clk = ~cpu_clk;
   end
   dram_bus ports[1:4]();
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   bus_if #(.writeable(1'b1), .cache_ops(1'b1), .posted(1'b1)) dbus();
   bus_if #(.address_bits(25), .writeable(1'b1), .posted(1'b1),
	    .snoop(1'b1)) mem();
   bit cpu_wrq;
   bit [31:0] cpu_wdata;
   assign dbus.wrq = cpu_wrq;
   assign dbus.wdata = cpu_wdata;
   assign dbus.wbe = 4'b1111;
   assign dbus.cbo = CBO_NONE;
   dcache_real #(.ram_size_bits(25), .size_bits(4), .WITH_DMA_SNOOP(1'b1))
   cache (
      .rst_n(rst_n), .clk(cpu_clk), .clken(1'b1),
      .dbus(dbus), .dmem(mem), .dma(dma),
      .lookup_a_i('0), .lookup_valid_i(1'b0), .lookup_hold_i(1'b0),
      .lookup_cbo_i('0), .lookup_wrq_i(1'b0)
   );
   wire [24:0] write_addr;
   wire write_stb, write_busy;
   max80_mem_bus bridge (
      .rst_n(rst_n), .clk(cpu_clk), .clken(1'b1),
      .mem(mem), .dram(ports[4]), .write_addr(write_addr),
      .write_stb(write_stb), .write_busy(write_busy)
   );
   bit abc_valid;
   wire abc_ready;
   dram_port #(.width(8)) abc (
      .bus(ports[1]), .prio(2'd3), .addr(25'b0), .wd(8'b0),
      .wstrb(1'b0), .valid(abc_valid), .rd(), .ready(abc_ready)
   );
   bit sd_valid;
   wire sd_ready;
   dram_port sd (
      .bus(ports[3]), .prio(2'd2), .addr(25'h200), .wd(32'b0),
      .wstrb(4'b0), .valid(sd_valid), .rd(), .ready(sd_ready)
   );
   bit spi_clk, spi_cs_n = 1'b1;
   tri [1:0] spi_io;
   bit [1:0] spi_data;
   bit spi_drive;
   assign spi_io = spi_drive ? spi_data : 2'bzz;
   wire esp_int, irq;
   bit esp_cpu_valid;
   esp device (
      .rst_n(rst_n), .sys_clk(cpu_clk), .sdram_clk(clk),
      .cpu_valid(esp_cpu_valid), .cpu_addr(5'd3),
      .cpu_wstrb(4'b0001), .cpu_wdata(32'd1), .cpu_rdata(), .irq(irq),
      .dram(ports[2]), .esp_int(esp_int), .spi_clk(spi_clk),
      .spi_io(spi_io), .spi_cs_n(spi_cs_n), .rtc_ctr(16'h1234)
   );
   wire [15:0] sr_dq;
   wire sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n;
   wire [1:0] sr_dqm;
   sdram #(.port1_count(4), .cpu_port(4), .bypass_port(1),
	   .WITH_DMA_SNOOP(1'b1)) controller (
      .rst_n(rst_n), .clk(clk), .init_tmr(rst_n), .rfsh_tmr(1'b0),
      .port1(ports), .dma(dma), .cpu_clk(cpu_clk), .cpu_clken(1'b1),
      .sr_cs_n(sr_cs_n), .sr_ras_n(sr_ras_n),
      .sr_cas_n(sr_cas_n), .sr_we_n(sr_we_n), .sr_dqm(sr_dqm),
      .sr_ba(), .sr_a(), .sr_dq(sr_dq),
      .dirty_pg(), .dirty_stb(), .write_addr(write_addr),
      .write_stb(write_stb), .write_busy(write_busy)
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

   int cpu_transfers, pending_cycles, max_pending_cycles, completion_edges;
   bit contend = 1;
   always @(posedge clk)
     if (device.mem_complete && !spi_cs_n &&
	 device.spi_clk_q == 2'b01 && device.spi_ctr == 0 &&
	 device.spi_state == device.st_io) begin
	completion_edges++;
	if (boundary_only)
	  contend = 0;
     end
   always @(posedge clk)
     if (device.mem_valid) begin
	pending_cycles <= pending_cycles + 1;
	if (device.mem_ready && pending_cycles > max_pending_cycles)
	  max_pending_cycles <= pending_cycles;
     end else
       pending_cycles <= 0;
   task automatic cpu(input bit wrq, input bit [31:0] addr);
      wait (contend);
      @(negedge cpu_clk);
      dbus.a = addr;
      dbus.valid = 1'b1;
      cpu_wrq = wrq;
      cpu_wdata = addr;
      do @(negedge cpu_clk); while (!dbus.ready);
      @(negedge cpu_clk);
      dbus.valid = 1'b0;
      wait (!dbus.busy);
      repeat (2) @(negedge cpu_clk);
      cpu_transfers++;
   endtask

   task automatic send_bits(input bit [31:0] value, input int bits);
      spi_drive = 1;
      for (int i = bits-2; i >= 0; i -= 2) begin
	 spi_data = value[i +: 2];
	 #spi_half_ps;
	 spi_clk = 1;
	 #spi_half_ps;
	 spi_clk = 0;
      end
   endtask
   task automatic receive_word(output bit [31:0] value);
      spi_drive = 0;
      for (int i = 30; i >= 0; i -= 2) begin
	 #spi_half_ps;
	 value[i +: 2] = spi_io;
	 spi_clk = 1;
	 #spi_half_ps;
	 spi_clk = 0;
      end
   endtask
   task automatic read_words(input int addr, input int words);
      bit [31:0] value, expected;
      spi_cs_n = 0;
      send_bits(32'h40, 8);
      send_bits(addr, 32);
      receive_word(value);
      for (int i = 0; i < words; i++) begin
	 receive_word(value);
	 expected = memory[(addr >> 2) + i];
	 expected = {expected[7:0], expected[15:8], expected[23:16], expected[31:24]};
	 assert (!device.cpu_irq[0] && value === expected)
	   else $fatal(1, "SPI read %h expected %h underrun=%b addr=%h half=%0d",
		       value, expected, device.cpu_irq[0], addr+i*4, spi_half_ps);
      end
      spi_cs_n = 1;
      #100000;
   endtask

   task automatic write_bytes(input int offset, input int bytes);
      bit [31:0] expected[3];
      for (int i = 0; i < 3; i++)
	expected[i] = memory['hc0 + i];
      spi_cs_n = 0;
      send_bits(0, 8);
      send_bits('h300 + offset, 32);
      for (int i = 0; i < bytes; i++) begin
	 send_bits('ha0 + i, 8);
	 expected[(offset+i)/4][((offset+i)%4)*8 +: 8] = 8'('ha0 + i);
      end
      spi_cs_n = 1;
      #1000000;
      for (int i = 0; i < 3; i++)
	assert (memory['hc0 + i] == expected[i])
	  else $fatal(1, "SPI partial write failed offset=%0d bytes=%0d word=%0d",
		      offset, bytes, i);
      assert (!device.cpu_irq[0])
	else $fatal(1, "SPI write overrun");
   endtask

   always @(posedge device.cpu_irq[0])
     $display("UNDERRUN time=%0t mem_valid=%b ready=%b pending=%b port=%b probe=%b/%b blocked=%b cache=%d dma=%d requests=%b",
	      $time, device.mem_valid, device.mem_ready,
	      controller.coherent.arbiter.dma_pending,
	      controller.coherent.arbiter.dma_port, dma.valid, dma.ready,
	      controller.coherent.arbiter.probe_blocked_q,
	      cache.state, cache.dma_state,
	      controller.coherent.arbiter.requests);

   initial begin
      #2000000000;
      $fatal(1, "ESP SPI test timed out");
   end
   initial begin
      dbus.a = 0;
      dbus.valid = 0;
      foreach (memory[i])
	memory[i] = 32'h12340000 + i;
      repeat (3) @(negedge clk);
      rst_n = 1;
      wait (controller.controller_ready);
      @(negedge cpu_clk);
      esp_cpu_valid = 1;
      repeat (2) @(negedge cpu_clk);
      esp_cpu_valid = 0;
      for (int offset = 0; offset < 4; offset++)
	for (int bytes = 1; bytes < 8; bytes++)
	  write_bytes(offset, bytes);
      fork
	 forever begin
	    wait (contend);
	    @(negedge clk);
	    abc_valid = 1;
	    wait (abc_ready);
	    @(negedge clk);
	    abc_valid = 0;
	    #387000;
	 end
	 forever begin
	    wait (contend);
	    @(negedge clk);
	    sd_valid = 1;
	    wait (sd_ready);
	    @(negedge clk);
	    sd_valid = 0;
	    wait (!sd_ready);
	    #sd_gap_ps;
	 end
	 forever begin
	    cpu(1, 32'h40000040);
	    cpu(0, 32'h40000080);
	    cpu(1, 32'h40000080);
	    cpu(0, 32'h40000040);
	 end
	 begin
	    for (int i = 0; i < (boundary_only ? 1 : 128); i++) begin
	       #(i * 97);
	       read_words('h100, boundary_only ? 16 : 8);
	       if (!boundary_only && i % 4 == 0) begin
		  read_words(0, 0);
		  read_words('h100, 1);
	       end
	       if (!boundary_only && i % 8 == 0)
		  write_bytes((i / 8) % 4, 7);
	    end
	 end
      join_any
      disable fork;
      assert (cpu_transfers > (boundary_only ? 0 : 128))
	else $fatal(1, "CPU contention producer stalled");
      assert (!boundary_only || completion_edges > 0)
	else $fatal(1, "Did not exercise a completion on an SPI word boundary");
      $display("ESP PASS half=%0d cpu_phase=%0d cpu=%0d maxlat=%0d boundaries=%0d",
	       spi_half_ps, cpu_phase, cpu_transfers, max_pending_cycles,
	       completion_edges);
      $finish;
   end
endmodule
