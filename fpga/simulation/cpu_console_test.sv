`timescale 1ns/1ps

module cpu_console_test;
   bit clk;
   always #9 clk = ~clk;
   bit rst_n;
   bus_if #(.writeable(1), .posted(1)) io();
   bus_if #(.address_bits(25), .writeable(1), .posted(1),
	    .snoop(1)) mem();
   bus_if #(.address_bits(25), .writeable(1), .preparable(1),
	    .probe(1)) dma();
   wire buserr;
   myriscv #(.RESET_PC(32'h30), .WITH_debug(1),
	     .WITH_debug_context(1), .IRQ_VECTOR_BITS(0),
	     .WITH_DMA_SNOOP(1), .WITH_Zkr(0),
	     .TCM_INIT_FILE("cpu_console_test.hex")) cpu (
      .rst_n(rst_n), .clk(clk), .clken(1'b1),
      .io(io), .mem(mem), .dma(dma), .buserr(buserr),
      .ctr_time(), .ctr_cycle(), .ctr_instret(),
      .irq('0), .irq_edge('0), .irq_intable('0), .irq_waitable('0),
      .irq_intack(), .haltreq(1'b0),
      .rng_data(1'b0), .rng_stb(1'b0), .rng_incr(1'b0),
      .rng_bist(1'b0), .rng_dead(1'b1), .rng_full()
   );
   assign mem.ready = 1'b0;
   assign mem.rdata = '0;
   assign mem.busy = 1'b0;
   assign mem.a_in = '0;
   assign mem.inval = 1'b0;
   assign dma.prepare = 1'b0;
   assign dma.valid = 1'b0;
   assign dma.a = '0;
   assign dma.wrq = 1'b0;
   assign dma.wbe = '0;
   assign dma.wdata = '0;

   wire valid;
   wire [31:0] addr, wdata;
   wire [3:0] wstrb;
   wire wait_n;
   max80_io_bus bridge (
      .rst_n(rst_n), .clk(clk), .clken(1'b1), .io(io),
      .valid(valid), .addr(addr), .wdata(wdata), .wstrb(wstrb),
      .rdata(32'b0), .wait_n(wait_n)
   );

   bit sdram_clk;
   always #3 sdram_clk = ~sdram_clk;
   dram_bus sd_dram();
   assign sd_dram.clk = sdram_clk;
   assign sd_dram.rst_n = rst_n;
   assign sd_dram.start = 1'b0;
   assign sd_dram.done = 1'b0;
   assign sd_dram.rstrb = '0;
   assign sd_dram.rd = '0;
   sdcard sd (
      .rst_n(rst_n), .clk(clk), .sdram_clk(sdram_clk),
      .sd_cs_n(), .sd_di(), .sd_sclk(),
      .sd_do(1'b1), .sd_cd_n(1'b0), .sd_irq_n(1'b1),
      .wdata(wdata), .rdata(), .valid(valid && addr[10:7] == 5),
      .wstrb(wstrb), .addr(addr[6:2]), .wait_n(wait_n), .irq(),
      .dram(sd_dram)
   );

   int writes;
   int accepts;
   bit valid_q;
   always @(posedge clk) begin
      valid_q <= valid;
      if (rst_n && valid && wait_n && wstrb[0])
	accepts++;
   end
   always @(posedge clk)
     if (rst_n) begin
	assert (!buserr) else $fatal(1, "CPU bus error");
	if (valid && !valid_q && wstrb[0]) begin
	   assert (addr == 32'hfffff980)
	     else $fatal(1, "Unexpected store address %h", addr);
	   case (writes)
	     0: assert (wdata[7:0] == "<") else $fatal(1, "First byte");
	     1: assert (wdata[7:0] == "#") else $fatal(1, "Second byte");
	     2: assert (wdata[7:0] == ">") else $fatal(1, "Third byte");
	     3: assert (wdata[7:0] == "A")
		  else $fatal(1, "C.ZEXT.H filename case conversion");
	     default: $fatal(1, "Duplicate console store");
	   endcase
	   writes++;
	end
     end

   initial begin
      repeat (3) begin
	 rst_n = 1'b0;
	 writes = 0;
	 accepts = 0;
	 repeat (10) @(negedge clk);
	 rst_n = 1'b1;
	 repeat (300) @(negedge clk);
	 assert (writes == 4 && accepts == 4)
	   else $fatal(1, "Console hung: %0d bytes queued, %0d acknowledged",
		       writes, accepts);
      end
      $display("CPU CONSOLE PASS");
      $finish;
   end
endmodule
