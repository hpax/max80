`timescale 1ns/1ps

module abcbus_test #(parameter abc_mhz = 6, response_budget_ns = 200,
		    dma_snoop = 1'b1, background_dma = 1'b0,
		    probe_delay = 20);
   // Quantize the half-period to ps precision to keep the 3:1 ratio exact.
   localparam realtime dram_period =
			     $floor(5.0e11 / iodev_const::SDRAM_CLOCK_HZ) * 0.002;
   realtime memory_select_time;
   always @(posedge abc.abc_read_select[3])
     memory_select_time = $realtime;
   bit sys_clk, dram_clk, host_clk;
   always #(dram_period * 1.5) sys_clk = ~sys_clk;
   always #(dram_period / 2) dram_clk = ~dram_clk;
   always #(500.0 / abc_mhz) host_clk = ~host_clk;
   bit rst_n;
   bit [4:0] timer;
   always @(posedge sys_clk) timer <= timer + 1'b1;

   bit abc_valid, map_valid;
   bit [31:0] cpu_addr, cpu_wdata;
   bit [3:0] cpu_wstrb = 4'b1111;
   wire [31:0] cpu_rdata, cpu_rdata_map;
   bit [15:0] host_addr;
   bit xmemfl_n = 1'b1;
   bit xinpstb_n = 1'b1;
   bit xoutpstb_n = 1'b1;
   bit [1:0] inp_n = 2'b11;
   tri [7:0] host_data;
   wire host_clock_pin = host_clk;
   wire [15:0] host_addr_pins = host_addr;
   wire xmemfl_pin = xmemfl_n;
   wire xinpstb_pin = xinpstb_n;
   wire xoutpstb_pin = xoutpstb_n;
   wire [1:0] inp_pins = inp_n;
   wire high_pin = 1'b1;
   wire [4:0] out_pins = 5'b11111;
   wire host_oe;
   wire [24:0] ram_addr;
   wire [7:0] ram_rd, ram_wd;
   wire ram_valid, ram_ready, ram_wstrb;
   dram_bus ports[1:3]();
   assign ports[3].req = 1'b0;
   assign ports[3].prio = 2'd1;
   assign ports[3].addr = '0;
   assign ports[3].wd = '0;
   assign ports[3].wstrb = '0;
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   generate if (dma_snoop) begin : cache
      integer pending;
      always @(negedge rst_n or posedge sys_clk)
	if (!rst_n)
	  pending <= '0;
	else if (!dma.valid)
	  pending <= 0;
	else if (pending < probe_delay)
	  pending <= pending + 1;
      assign dma.ready = dma.valid && pending == probe_delay;
      assign dma.hit = 1'b0;
      assign dma.rdata = '0;
   end endgenerate
   bit background_active, background_valid;
   bit refresh_active;
   bit [1:0] refresh_timer;
   always @(posedge dram_clk) refresh_timer <= refresh_timer + 1'b1;
   wire background_ready;
   wire [15:0] sr_dq;
   bit [15:0] read_data;
   int reads;
   bit [24:0] expected_addr;
   realtime worst_idle, worst_busy, worst_refresh;
   realtime cpu_launch;

   abcbus #(.sdram_base_addr(32'h40000000)) abc (
      .rst_n (rst_n), .sys_clk (sys_clk), .sdram_clk (dram_clk),
      .stb_1mhz (timer == 0), .stb_50us (1'b0),
      .abc_valid (abc_valid), .map_valid (map_valid),
      .cpu_addr (cpu_addr), .cpu_wdata (cpu_wdata), .cpu_wstrb (cpu_wstrb),
      .cpu_rdata (cpu_rdata), .cpu_rdata_map (cpu_rdata_map), .irq (),
      .abc_clk (host_clock_pin), .abc_clk_s (), .abc_a (host_addr_pins),
      .abc_d (host_data), .abc_d_oe (host_oe),
      .abc_rst_n (high_pin), .abc_cs_n (high_pin),
      .abc_out_n (out_pins), .abc_inp_n (inp_pins),
      .abc_xmemfl_n (xmemfl_pin), .abc_xmemw800_n (high_pin),
      .abc_xmemw80_n (high_pin), .abc_xinpstb_n (xinpstb_pin),
      .abc_xoutpstb_n (xoutpstb_pin),
      .abc_rdy_x (), .abc_resin_x (), .abc_int80_x (),
      .abc_int800_x (), .abc_nmi_x (), .abc_xm_x (), .abc_host (),
      .exth_ha (), .exth_hb (), .exth_hc (1'b0), .exth_hd (),
      .exth_he (), .exth_hf (), .exth_hg (), .exth_hh (1'b0),
      .sdram_addr (ram_addr), .sdram_rd (ram_rd),
      .sdram_valid (ram_valid), .sdram_ready (ram_ready),
      .sdram_wd (ram_wd), .sdram_wstrb (ram_wstrb)
   );
   dram_port #(8) abc_port (
      .bus (ports[1]), .prio (2'd3), .addr (ram_addr),
      .rd (ram_rd), .valid (ram_valid), .ready (ram_ready),
      .wd (ram_wd), .wstrb (ram_wstrb)
   );
   dram_port #(32) background_port (
      .bus (ports[2]), .prio (2'd1), .addr (25'h8000),
      .rd (), .valid (background_valid), .ready (background_ready),
      .wd (32'h12345678), .wstrb (4'b1111)
   );
   sdram #(.port1_count(3), .cpu_port(background_dma ? 3 : 2),
	   .bypass_port(1), .WITH_DMA_SNOOP(dma_snoop)) controller (
      .rst_n (rst_n), .clk (dram_clk), .init_tmr (rst_n),
      .rfsh_tmr (refresh_active && refresh_timer == 0), .port1 (ports),
      .dma (dma), .cpu_clk (sys_clk), .cpu_clken (1'b1),
      .sr_cs_n (), .sr_ras_n (), .sr_cas_n (), .sr_we_n (),
      .sr_dqm (), .sr_ba (), .sr_a (), .sr_dq (sr_dq),
      .dirty_pg (), .dirty_stb (), .write_addr (),
      .write_stb (), .write_busy ()
   );
   // Constant data during each read burst, released during writes.
   assign sr_dq = controller.dram_d_en ? 16'hzzzz : read_data;
   always @(negedge dram_clk)
     background_valid <= rst_n && background_active && !background_ready;
   always @(posedge dram_clk)
     if (rst_n && ports[1].start) begin
	assert (ports[1].addr == expected_addr && !ports[1].wrack)
	  else $fatal(1, "Incorrect ABC memory map or transaction type");
	reads++;
     end
   always @(posedge sys_clk)
     if (rst_n && dma.valid)
       assert (dma.a == 25'h8000)
	 else $fatal(1, "ABC request disturbed the held background probe");
   always @(posedge dram_clk)
     if (rst_n && abc.cpu_xmmask && |cpu_wstrb[1:0])
	assert ($realtime - cpu_launch >= 2 * dram_period - 0.002)
	  else $fatal(1, "XMMASK CPU data did not get two SDRAM periods");

   task automatic cpu_write(input bit is_map, input bit [31:0] addr,
			    input bit [31:0] data, input bit [3:0] lanes = 4'b1111);
      @(posedge sys_clk);
      #0.001;
      cpu_launch = $realtime;
      cpu_addr = addr;
      cpu_wdata = data;
      cpu_wstrb = lanes;
      abc_valid = !is_map;
      map_valid = is_map;
      @(posedge sys_clk);
      #0.001;
      abc_valid = 1'b0;
      map_valid = 1'b0;
      @(posedge sys_clk);
      #0.001;
   endtask

   task automatic check_last_read(input bit [15:0] addr,
				  input bit valid = 1'b1);
      @(negedge sys_clk);
      cpu_addr = 32'h18;
      #0.001;
      assert (cpu_rdata == {15'b0, valid, addr})
	else $fatal(1, "Last XMEMFL# read: expected %h/%b, got %h",
		    addr, valid, cpu_rdata);
   endtask

   task automatic memory_read(input int phase, input int slot,
			      input int contention, input bit [15:0] addr,
			      input bit bank);
      bit [7:0] expected_data;
      realtime started, latency, output_enable;
      int before_reads;
      before_reads = reads;
      expected_data = 8'(before_reads * 37 + 19);
      read_data = addr[0] ? {expected_data, ~expected_data} :
			   {~expected_data, expected_data};
      expected_addr = {15'(bank ? 15'h180 : 15'h100), addr[9:0]};
      host_addr = addr;
      // The address must precede XMEMFL# by at least 100 ns.
      #100;
      @(negedge sys_clk);
      #(phase + slot * dram_period);
      started = $realtime;
      xmemfl_n = 1'b0;
      fork : await_data
	 begin
	    wait (host_oe);
	    output_enable = $realtime;
	    wait (ram_ready && host_oe && host_data === expected_data);
	    latency = $realtime - started;
	    assert (abc.abc_read_select[3] &&
		    $realtime - memory_select_time >= 2 * dram_period)
	      else $fatal(1, "ABC memory select did not get two SDRAM periods");
	    assert ($realtime - output_enable >= 3 * dram_period)
	      else $fatal(1, "ABC memory OE asserted too late for the bus buffer");
	 end
	 begin
	    #(response_budget_ns);
	    $fatal(1, "ABC %0d MHz read exceeded %0d ns: contention=%0d phase=%0d slot=%0d",
		   abc_mhz, response_budget_ns, contention, phase, slot);
	 end
      join_any
      disable await_data;
      assert (reads == before_reads + 1);
      if (contention == 2) begin
	 if (latency > worst_refresh) worst_refresh = latency;
      end else if (contention == 1) begin
	 if (latency > worst_busy) worst_busy = latency;
      end else if (latency > worst_idle) worst_idle = latency;
      #20;
      xmemfl_n = 1'b1;
      wait (!ram_valid && !ram_ready && !host_oe);
      #(dram_period * 2);
      check_last_read(addr);
   endtask

   task automatic io_read(input bit mac, input bit [15:0] addr,
			  input bit [7:0] data);
      host_addr = addr;
      #100;
      if (mac) xinpstb_n = 1'b0;
      else inp_n = addr[0] ? 2'b01 : 2'b10;
      #100;
      assert (host_oe && host_data === data)
	else $fatal(1, "Incorrect ABC I/O read data at %h", addr);
      xinpstb_n = 1'b1;
      inp_n = 2'b11;
      wait (!host_oe);
      #(dram_period * 2);
      check_last_read(16'h1280);
   endtask

   task automatic unmapped_read(input bit [15:0] addr);
      int before_reads = reads;
      host_addr = addr;
      #100;
      xmemfl_n = 1'b0;
      #100;
      assert (!host_oe && reads == before_reads)
	else $fatal(1, "Unmapped read generated a memory response");
      xmemfl_n = 1'b1;
      host_addr = ~addr; // Address changes at release must not change the trace.
      repeat (3) @(negedge sys_clk);
      check_last_read(addr);
   endtask

   initial begin
      repeat (3) @(negedge sys_clk);
      rst_n = 1'b1;
      check_last_read(16'h0000, 1'b0);
      cpu_write(1'b0, 32'h00, 32'h200); // Force ABC800.
      cpu_write(1'b0, 32'h20, 32'h80000040); // MAC ports 40/41.
      cpu_write(1'b0, 32'h24, 32'h00000008); // Bank-switch page 3xxx.
      cpu_write(1'b0, 32'h14, 32'h0003b6d2); // Both 4680 IN ports.
      cpu_write(1'b1, 32'(4 * 4), 32'h40040007);
      cpu_write(1'b1, 32'((64 + 13) * 4), 32'h40060007);
      wait (abc.abc_clk_active && !abc.abc80);
      cpu_write(1'b0, 32'h00, 32'h0); // Check automatic type detection.
      xinpstb_n = 1'b0;
      xoutpstb_n = 1'b0;
      wait (abc.abc80);
      xinpstb_n = 1'b1;
      xoutpstb_n = 1'b1;
      wait (!abc.abc80);
      for (int phase = 0; phase < 18; phase++)
	memory_read(phase, 0, 0, 16'h1280, 1'b0);
      background_active = 1'b1;
      for (int slot = 0; slot < 11; slot++)
	for (int phase = 0; phase < 18; phase++)
	  memory_read(phase, slot, 1, 16'h3405, 1'b1);
      background_active = 1'b0;
      refresh_active = 1'b1;
      for (int slot = 0; slot < 11; slot++)
	for (int phase = 0; phase < 18; phase++)
	  memory_read(phase, slot, 2, 16'h1280, 1'b0);
      refresh_active = 1'b0;
      io_read(1'b1, 16'h40, 8'h08);
      io_read(1'b1, 16'h41, 8'h00);
      cpu_write(1'b0, 32'h24, 32'h00005a00, 4'b0010);
      cpu_write(1'b0, 32'h24, 32'h000000a6, 4'b0001);
      io_read(1'b1, 16'h40, 8'ha6);
      io_read(1'b1, 16'h41, 8'h5a);
      io_read(1'b0, 16'h00, 8'hd2);
      io_read(1'b0, 16'h01, 8'hb6);
      // Isolate the output mux from the known-buggy SAM state machine
      // and verify that its full byte, not an implicit one-bit net, wins.
      cpu_write(1'b0, 32'h28, 32'h8000);
      force abc.sam.dout_oe = 1'b1;
      force abc.sam.dout = 8'ha6;
      #100;
      assert (host_oe && host_data === 8'ha6);
      force abc.sam.dout = 8'h5a;
      #100;
      assert (host_oe && host_data === 8'h5a);
      release abc.sam.dout;
      release abc.sam.dout_oe;
      cpu_write(1'b0, 32'h28, 32'h0);
      for (int slot = 0; slot < 3; slot++) begin
	 @(negedge sys_clk);
	 #(slot * dram_period);
	 unmapped_read(16'h6153 + 16'(slot));
      end
      host_addr = 16'h619d;
      #100;
      check_last_read(16'h6155);
      rst_n = 1'b0;
      repeat (3) @(negedge sys_clk);
      check_last_read(16'h0000, 1'b0);
      $display("ABC %0d MHz checks passed: %0d reads, idle %.3f ns, DMA %.3f ns, refresh %.3f ns",
	       abc_mhz, reads, worst_idle, worst_busy, worst_refresh);
      $finish;
   end
   initial begin
      #1000000;
      $fatal(1, "ABC test timed out");
   end
endmodule
