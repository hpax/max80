// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module spirom_test;
   bit clk, dram_clk, rom_clk;
   always #15 clk = ~clk;
   always #5 dram_clk = ~dram_clk;
   always #4 rom_clk = ~rom_clk;
   bit rst_n;
   dram_bus ports[1:2]();
   bus_if #(.address_bits(25), .writeable(1'b1),
	    .preparable(1'b1), .probe(1'b1)) dma();
   bus_if #(.address_bits(25), .writeable(1'b1), .posted(1'b1),
	    .snoop(1'b1)) mem();
   wire [24:0] write_addr;
   wire write_stb, write_busy;
   wire sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n;
   wire [1:0] sr_dqm;
   wire [15:0] sr_dq;
   wire irq;
   bit cpu_valid;
   bit [2:0] cpu_addr;
   bit [31:0] cpu_wdata;
   wire [31:0] cpu_rdata;
   tri [1:0] spi_io;
   bit fifo_req;
   bit [1:0] fifo_data;
   assign mem.wdata = '0;
   assign mem.wbe = '0;
   assign mem.wrq = 1'b0;

   spirom rom (
      .rst_n (rst_n), .rom_clk (rom_clk), .ram_clk (dram_clk),
      .sys_clk (clk), .spi_sck (), .spi_io (spi_io), .spi_cs_n (),
      .ram (ports[1]), .cpu_rdata (cpu_rdata),
      .cpu_wdata (cpu_wdata), .cpu_valid (cpu_valid),
      .cpu_wstrb (4'b1111), .cpu_addr (cpu_addr), .irq (irq)
   );
   max80_mem_bus bridge (
      .rst_n (rst_n), .clk (clk), .clken (1'b1), .mem (mem),
      .dram (ports[2]), .write_addr (write_addr),
      .write_stb (write_stb), .write_busy (write_busy)
   );
   sdram #(.port1_count(2)) controller (
      .rst_n (rst_n), .clk (dram_clk), .init_tmr (rst_n),
      .rfsh_tmr (1'b0), .port1 (ports),
      .dma (dma), .cpu_clk (clk), .cpu_clken (1'b1),
      .sr_cs_n (sr_cs_n), .sr_ras_n (sr_ras_n),
      .sr_cas_n (sr_cas_n), .sr_we_n (sr_we_n), .sr_dqm (sr_dqm),
      .sr_ba (), .sr_a (), .sr_dq (sr_dq),
      .dirty_pg (), .dirty_stb (),
      .write_addr (write_addr), .write_stb (write_stb),
      .write_busy (write_busy)
   );

   bit [31:0] expected_data[256];
   bit [24:0] expected_addr[256];
   int expected_writes, accepted_writes, physical_writes, snoops;
   bit second_half;
   time previous_write;

   always @(posedge dram_clk)
     if (rst_n && write_stb) begin
	assert (write_busy && accepted_writes < expected_writes);
	assert (write_addr == expected_addr[accepted_writes]);
	assert (ports[1].wd == expected_data[accepted_writes]);
	assert (ports[1].wstrb == 4'b1111);
	if (accepted_writes)
	  assert ($time - previous_write >= 110)
	    else $fatal(1, "Standard writes exceeded snoop bandwidth");
	previous_write = $time;
	accepted_writes++;
     end

   always @(negedge dram_clk)
     if (rst_n) begin
	if (second_half) begin
	   assert (sr_dqm == 2'b00 &&
		   sr_dq === expected_data[physical_writes][31:16])
	     else $fatal(1, "Incorrect upper halfword at SDRAM pins");
	   physical_writes++;
	   second_half = 1'b0;
	end else if ({sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n} == 4'b0100) begin
	   assert (sr_dqm == 2'b00 &&
		   sr_dq === expected_data[physical_writes][15:0])
	     else $fatal(1, "Incorrect lower halfword at SDRAM pins");
	   second_half = 1'b1;
	end
     end

   always @(posedge clk)
     if (rst_n && mem.inval) begin
	assert (snoops < accepted_writes &&
		mem.a_in == expected_addr[snoops])
	  else $fatal(1, "Lost, duplicate, or reordered ROM snoop");
	snoops++;
     end

   task automatic cpu_write(input bit [2:0] addr, input bit [31:0] data);
      @(negedge clk);
      cpu_addr = addr;
      cpu_wdata = data;
      cpu_valid = 1'b1;
      @(negedge clk);
      cpu_valid = 1'b0;
      @(negedge clk);
   endtask

   task automatic transfer(input bit from_spi, input int words,
			   input bit [24:0] addr);
      int first;
      first = expected_writes;
      for (int i = 0; i < words; i++) begin
	 expected_addr[expected_writes] = addr + 25'(i * 4);
	 expected_data[expected_writes] =
	   from_spi ? (32'h67452301 ^ (32'(i) * 32'h01010101)) : 32'b0;
	 expected_writes++;
      end
      wait (irq);
      cpu_write(3'd0, {7'b0, addr});
      cpu_write(3'd2, 32'h20000000 | (from_spi ? 32'h01000000 : 0) |
		     32'(words * 4));
      assert (!irq);
      if (from_spi) begin
	 // Exercise the changed FIFO-to-RAM path using the real vendor
	 // FIFO, independently of the unchanged SPI pin-side protocol.
	 repeat (20) @(negedge rom_clk);
	 assert (accepted_writes == first);
	 for (int i = first; i < expected_writes; i++) begin
	    for (int b = 0; b < 4; b++)
	      for (int p = 0; p < 4; p++) begin
		 @(negedge rom_clk);
		 fifo_data = 2'(expected_data[i] >> (b * 8 + 6 - p * 2));
		 fifo_req = 1'b1;
	      end
	    @(negedge rom_clk);
	    fifo_req = 1'b0;
	    repeat (20) @(negedge rom_clk);
	 end
      end
      wait (irq && !write_busy);
      repeat (4) @(posedge clk);
      assert (accepted_writes == expected_writes &&
	      physical_writes == expected_writes && snoops == expected_writes);
      cpu_addr = 3'd0;
      #1;
      assert (cpu_rdata == {7'b0, addr});
   endtask

   initial begin
      mem.a = '0;
      mem.valid = 1'b0;
      force rom.spi_ram_in_req = fifo_req;
      force rom.spi_in_data = fifo_data;
      repeat (3) @(negedge clk);
      rst_n = 1'b1;
      transfer(1'b0, 1, 25'h1004);
      transfer(1'b0, 3, 25'h1ffc);
      transfer(1'b0, 64, 25'h2400);
      transfer(1'b1, 1, 25'h3004);
      transfer(1'b1, 5, 25'h3ffc);
      $display("MAX80 ROM DMA checks passed: %0d writes and snoops", snoops);
      $finish;
   end

   initial begin
      #100000;
      $fatal(1, "ROM DMA test timed out");
   end
endmodule
