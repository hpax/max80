// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module cpu_bus_test #(parameter clock_ratio = 3);
   bit clk = 1'b0;
   bit dram_clk = (clock_ratio % 2 == 0);
   always #(5 * clock_ratio) clk = ~clk;
   always #5 dram_clk = ~dram_clk;

   bit rst_n = 1'b0;
   bit clken = 1'b1;
   bus_if #(.writeable(1'b1), .posted(1'b1)) io();
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   bus_if #(.address_bits(25), .writeable(1'b1), .posted(1'b1),
	    .snoop(1'b1)) mem();
   dram_bus dram();

   bit io_pending;
   bit io_wrq;
   logic [3:0] io_wbe;
   assign io.valid = io_pending & ~io.ready;
   assign io.wrq = io_wrq;
   assign io.wbe = io_wbe;
   assign io.wdata = 32'h87654321;

   wire io_valid;
   wire [31:0] io_addr, io_wdata;
   wire [3:0] io_wstrb;
   bit wait_n;
   bit [31:0] io_rdata = 32'h12345678;
   max80_io_bus io_bridge (
      .rst_n (rst_n), .clk (clk), .clken (clken), .io (io),
      .valid (io_valid), .addr (io_addr), .wdata (io_wdata),
      .wstrb (io_wstrb), .rdata (io_rdata), .wait_n (wait_n)
   );

   bit mem_wrq;
   logic [3:0] mem_wbe;
   assign mem.wrq = mem_wrq;
   assign mem.wbe = mem_wbe;
   assign mem.wdata = 32'hdeadbeef;
   bit [24:0] write_addr;
   bit write_stb, write_busy;
   max80_mem_bus #(.sdram_cycles(clock_ratio)) mem_bridge (
      .rst_n (rst_n), .clk (clk), .clken (clken),
      .mem (mem), .dram (dram),
      .write_addr (write_addr), .write_stb (write_stb),
      .write_busy (write_busy)
   );
   assign dram.rst_n = rst_n;
   assign dram.clk = dram_clk;

   dram_bus controller_port[1:1]();
   bit [24:0] rom_addr = 25'h2400;
   bit rom_valid;
   wire rom_ready;
   wire [24:0] controller_write_addr;
   wire controller_write_stb, controller_write_busy;
   bit controller_done;
   int rom_words;
   dram_port #(32) rom_port (
      .bus (controller_port[1]), .prio (2'd0), .addr (rom_addr),
      .rd (), .valid (rom_valid), .ready (rom_ready),
      .wd (32'h12345678), .wstrb (4'b1111)
   );

   sdram controller (
      .rst_n (rst_n), .clk (dram_clk),
      .init_tmr (rst_n), .rfsh_tmr (1'b0),
      .sr_cs_n (), .sr_ras_n (), .sr_cas_n (), .sr_we_n (),
      .sr_dqm (), .sr_ba (), .sr_a (), .sr_dq (),
      .port1 (controller_port),
      .dma (dma), .cpu_clk (clk), .cpu_clken (clken),
      .dirty_pg (), .dirty_stb (),
      .write_addr (controller_write_addr),
      .write_stb (controller_write_stb),
      .write_busy (controller_write_busy)
   );

   int io_accepts;
   int dram_accepts;
   int snoops;
   logic [24:0] last_snoop;
   bit [2:0] source_strobe;
   wire [2:0] fast_strobe;
   int fast_pulses[3];
   max80_clock_strobe #(.width(3)) strobe_bridge (
      .rst_n (rst_n), .clk (dram_clk),
      .source (source_strobe), .strobe (fast_strobe)
   );
   always @(posedge dram_clk)
     if (rst_n)
       for (int i = 0; i < 3; i++)
	 if (fast_strobe[i])
	   fast_pulses[i]++;

   time read_data_time;
   always @(posedge dram_clk)
     if (dram.rstrb[1])
       read_data_time = $time;

   always @(posedge clk) begin
      if (rst_n & io_valid & wait_n)
	io_accepts++;
      if (rst_n & mem.inval) begin
	snoops++;
	last_snoop = mem.a_in;
      end
      if (rst_n & mem.valid & mem.ready & !mem.wrq)
	assert ($time - read_data_time >= 10 * (clock_ratio + 1))
	  else $fatal(1, "DRAM read multicycle assumption violated");
   end
   always @(posedge dram_clk)
     if (rst_n & dram.start & dram.req)
       dram_accepts++;

   task automatic tick;
      @(posedge clk);
      #1;
   endtask

   task automatic respond(input bit wrq, input logic [3:0] wbe);
      wait (dram.req);
      #1;
      assert (dram.addr == (mem.a & 25'h1fffffc));
      assert (dram.wstrb == (wrq ? wbe : 4'b0))
	else $fatal(1, "Read byte enables became a write request");
      @(negedge dram_clk);
      dram.start = 1'b1;
      dram.wrack = wrq;
      dram.done = wrq;
      write_busy = wrq;
      @(negedge dram_clk);
      dram.start = 1'b0;
      dram.done = 1'b0;
      if (!wrq) begin
	 dram.rd = 16'hcdef;
	 dram.rstrb = 2'b01;
	 @(negedge dram_clk);
	 dram.rd = 16'h89ab;
	 dram.rstrb = 2'b10;
	 @(negedge dram_clk);
	 dram.rstrb = 2'b00;
      end
      repeat (3) @(negedge dram_clk);
      write_busy = 1'b0;
   endtask

   task automatic finish_mem;
      wait (mem.ready);
      @(posedge clk);
      #1;
   endtask

   initial begin
      io.a = 32'hfffff980;
      mem.a = '0;
      mem.valid = 1'b0;
      dram.start = 1'b0;
      dram.wrack = 1'b0;
      dram.done = 1'b0;
      dram.rstrb = '0;
      dram.rd = '0;
      dram.addr0 = 1'b0;
      io_wbe = 4'b1111;
      mem_wbe = 4'b1111;
      tick();
      rst_n = 1'b1;

      // A delayed I/O read must not use undefined write byte enables.
      io_pending = 1'b1;
      repeat (3) begin
	 tick();
	 assert (!io.ready && !(|io_wstrb) && io_valid);
	 assert (io.busy)
	   else $fatal(1, "Waiting I/O request missing from FENCE busy");
      end
      wait_n = 1'b1;
      tick();
      assert (io.ready && !io_valid && !(|io_wstrb));
      assert (!io.busy);
      assert (io.rdata == io_rdata && io_accepts == 1);
      io_pending = 1'b0;
      tick();
      assert (!io.ready);

      io_wrq = 1'b1;
      io_wbe = 4'b0101;
      io_pending = 1'b1;
      #1;
      assert (io_wstrb == 4'b0101 && io_wdata == 32'h87654321)
	else $fatal(1, "I/O write lanes %b data %h valid %b ready %b",
		    io_wstrb, io_wdata, io_valid, io.ready);
      clken = 1'b0;
      tick();
      assert (!io_valid && !(|io_wstrb) && !io.ready);
      clken = 1'b1;
      tick();
      assert (io.ready && io_accepts == 2);
      io_pending = 1'b0;
      tick();

      // A write without enabled lanes is a no-op, not a destructive read.
      io_pending = 1'b1;
      io_wbe = 4'b0000;
      wait_n = 1'b0;
      tick();
      assert (io.ready && !io_valid && io_accepts == 2);
      io_pending = 1'b0;
      tick();

      mem.a = 25'h12340;
      mem.valid = 1'b1;
      mem_wrq = 1'b0;
      #1;
      assert (mem.busy)
	else $fatal(1, "Waiting memory request missing from FENCE busy");
      fork
	 respond(1'b0, 4'b1111);
	 begin
	    wait (mem.ready);
	    #1;
	    assert (mem.rdata == 32'h89abcdef);
	    assert (mem.a_in == mem.a && !mem.inval);
	    finish_mem();
	 end
      join
      assert (dram_accepts == 1);

      // Leave valid asserted to request the next transaction.
      mem.a = 25'h12344;
      mem_wrq = 1'b1;
      mem_wbe = 4'b0010;
      fork
	 respond(1'b1, 4'b0010);
	 begin
	    wait (mem.ready);
	    #1;
	    assert (mem.busy && !dram.req);
	    clken = 1'b0;
	    repeat (2) tick();
	    assert (mem.ready && !dram.req);
	    clken = 1'b1;
	    finish_mem();
	    mem.valid = 1'b0;
	 end
      join
      assert (dram_accepts == 2);
      repeat (2) tick();
      assert (!mem.busy);

      mem.valid = 1'b1;
      mem_wbe = 4'b0000;
      tick();
      assert (mem.ready && !dram.req && dram_accepts == 2);
      finish_mem();
      mem.valid = 1'b0;

      // Capture a one-cycle write notification in every SDRAM phase.
      for (int phase = 0; phase < clock_ratio; phase++) begin
	 int before_snoops;
	 before_snoops = snoops;
	 @(negedge clk);
	 @(negedge dram_clk);
	 repeat (phase) @(negedge dram_clk);
	 write_addr = 25'h23400 + 25'(phase * 4);
	 write_stb = 1'b1;
	 @(negedge dram_clk);
	 write_stb = 1'b0;
	 repeat (4) tick();
	 assert (snoops == before_snoops + 1 && last_snoop == write_addr)
	   else $error("Snoop phase %0d: count %0d expected %0d addr %h expected %h",
		       phase, snoops, before_snoops + 1, last_snoop, write_addr);
      end

      // Consecutive standard transactions exercise changing CPU phases.
      begin
	 int before_snoops;
	 before_snoops = snoops;
	 for (int i = 0; i < 24; i++) begin
	    @(negedge dram_clk);
	    write_addr = 25'h28000 + 25'(i * 4);
	    write_stb = 1'b1;
	    @(negedge dram_clk);
	    write_stb = 1'b0;
	    repeat (9) @(negedge dram_clk);
	 end
	 repeat (4) tick();
	 assert (snoops == before_snoops + 24 &&
		 last_snoop == 25'h2805c)
	   else $fatal(1, "Consecutive snoops: %0d expected %0d",
		       snoops, before_snoops + 24);
      end

      // A full source-clock pulse must produce only one fast-clock pulse.
      repeat (8) begin
	 @(negedge clk);
	 source_strobe = 3'b111;
	 @(negedge clk);
	 source_strobe = '0;
	 @(negedge clk);
      end
      repeat (2) tick();
      for (int i = 0; i < 3; i++)
	assert (fast_pulses[i] == 8);
      rst_n = 1'b0;
      repeat (2) tick();
      assert (fast_strobe == '0);
      rst_n = 1'b1;
      repeat (2) tick();
      for (int i = 0; i < 3; i++)
	assert (fast_pulses[i] == 8);

      for (int phase = 0; phase < clock_ratio; phase++) begin
	 mem.a = 25'h30000 + 25'(phase * 4);
	 mem_wrq = 1'b0;
	 mem.valid = 1'b1;
	 fork
	    begin
	       repeat (phase) @(negedge dram_clk);
	       respond(1'b0, 4'b1111);
	    end
	    begin
	       finish_mem();
	       mem.valid = 1'b0;
	    end
	 join
	 tick();
      end

      // A simultaneous DMA invalidation must not change a read fill's address.
      mem.a = 25'h34500;
      mem_wrq = 1'b0;
      mem_wbe = 4'b0010;
      mem.valid = 1'b1;
      fork
	 respond(1'b0, 4'b0010);
	 begin
	    wait (mem.ready);
	    clken = 1'b0;
	    @(negedge dram_clk);
	    write_addr = 25'h45600;
	    write_stb = 1'b1;
	    @(negedge dram_clk);
	    write_stb = 1'b0;
	    repeat (2) tick();
	    assert (mem.a_in == mem.a && !mem.inval);
	    clken = 1'b1;
	    finish_mem();
	    mem.valid = 1'b0;
	 end
      join
      repeat (4) tick();
      assert (last_snoop == 25'h45600);

      wait (controller_done);
      $display("MAX80 CPU bus checks passed");
      $finish;
   end

   initial begin
      wait (rst_n);
      for (int i = 0; i < 24; i++) begin
	 @(negedge dram_clk);
	 rom_valid = 1'b1;
	 wait (controller_port[1].start);
	 #1;
	 assert (controller_write_stb && controller_write_busy &&
		 controller_write_addr == rom_addr);
	 wait (rom_ready);
	 @(negedge dram_clk);
	 rom_valid = 1'b0;
	 rom_addr += 25'd4;
	 rom_words++;
	 @(negedge dram_clk);
      end
      controller_done = 1'b1;
   end

   initial begin
      #100000;
      $fatal(1, "CPU bus test timed out");
   end
endmodule
