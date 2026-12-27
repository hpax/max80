`timescale 1ns/1ps

module cpu_csr_test #(parameter int memory_delay = 4);
   bit clk;
   always #9 clk = ~clk;
   bit rst_n;
   bus_if #(.writeable(1), .posted(0)) io();
   bus_if #(.address_bits(25), .writeable(1), .posted(1),
	    .snoop(1)) mem();
   bus_if #(.address_bits(25), .writeable(1), .preparable(1),
	    .probe(1)) dma();
   wire buserr;
   myriscv #(.RESET_PC(32'h30), .WITH_Zkr(0),
	     .tcm_base(0), .tcm_size_bits(14), .ram_base(32'h4000),
	     .ram_size_bits(25), .icache_size_bits(12), .dcache_size_bits(12),
	     .TCM_INIT_FILE("cpu_csr_test.hex")) cpu (
      .rst_n(rst_n), .clk(clk), .clken(1'b1),
      .io(io), .mem(mem), .dma(dma), .buserr(buserr),
      .ctr_time(), .ctr_cycle(), .ctr_instret(),
      .irq('0), .irq_edge('0), .irq_intable('1), .irq_waitable('1),
      .irq_intack(), .haltreq(1'b0),
      .rng_data(1'b0), .rng_stb(1'b0), .rng_incr(1'b0),
      .rng_bist(1'b0), .rng_dead(1'b1), .rng_full()
   );
   // The core suppresses valid during ready, so acknowledge on the next cycle.
   always @(posedge clk)
     if (!rst_n)
       io.ready <= 1'b0;
     else
       io.ready <= io.valid;
   assign io.rdata = '0;
   assign io.busy = 1'b0;
   assign io.a_in = '0;
   assign io.inval = 1'b0;
   assign mem.rdata = 32'h12345678;
   assign mem.busy = 1'b0;
   assign mem.a_in = '0;
   assign mem.inval = 1'b0;
   assign dma.prepare = 1'b0;
   assign dma.valid = 1'b0;
   assign dma.a = '0;
   assign dma.wrq = 1'b0;
   assign dma.wbe = '0;
   assign dma.wdata = '0;

   int memory_wait;
   int memory_reads;
   assign mem.ready = memory_wait >= memory_delay;
   always @(posedge clk)
     if (!rst_n) begin
	memory_wait <= 0;
	memory_reads <= 0;
     end else if (mem.valid && !mem.ready)
	memory_wait <= memory_wait + 1;
     else begin
	memory_wait <= 0;
	if (mem.valid && mem.ready) begin
	   assert (!mem.wrq) else $fatal(1, "Unexpected memory write");
	   memory_reads <= memory_reads + 1;
	end
     end

   int writes;
   int expected[7] = '{2, 0, 2, 0, 2, 10, 2};
   always @(posedge clk)
     if (rst_n) begin
	assert (!buserr) else $fatal(1, "CPU bus error");
	if (io.valid) begin
	   assert (io.wrq && io.a == 32'hfffffa00 && io.wbe == 4'hf)
	     else $fatal(1, "Unexpected I/O operation");
	   assert (writes < 7) else $fatal(1, "Duplicate result");
	   assert (io.wdata == expected[writes])
	     else $fatal(1, "CSR result %0d: got %h, expected %h",
			 writes, io.wdata, expected[writes]);
	   writes++;
	end
     end

   initial begin
      for (int run = 0; run < 3; run++) begin
	 rst_n = 1'b0;
	 writes = 0;
	 repeat (10) @(negedge clk);
	 rst_n = 1'b1;
	 repeat (3000) @(negedge clk);
	 assert (writes == 7 && (run != 0 || memory_reads >= 3))
	   else $fatal(1, "Missing CSR results or cache misses: writes=%0d reads=%0d pc=%h",
		       writes, memory_reads, cpu.backend.e_pc);
      end
      $display("CPU CSR PASS memory_delay=%0d", memory_delay);
      $finish;
   end
endmodule
