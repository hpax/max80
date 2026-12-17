// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

// Pin-level card, real coherent SDRAM arbiter/port, and a delayed CPU probe.
// The probe represents a dirty cache line; dram_cache_test separately exercises
// the actual MyRISCV cache implementation.
module sdcard_test #(parameter phase = 0, parameter card_busy_delay = 8);
   bit fast, cpu, rst_n;
   always #3 fast = ~fast;
   initial begin
      #phase;
      forever #9 cpu = ~cpu;
   end
   bit valid;
   bit [4:0] addr;
   bit [3:0] wstrb;
   bit [31:0] wdata;
   wire [31:0] rdata;
   wire wait_n, irq, cs, sclk, mosi;
   logic miso = 1;
   bit removed;
   dram_bus ports[1:4]();
   bus_if #(.address_bits(25), .writeable(1), .preparable(1), .probe(1)) probe();
   sdcard #(.with_irq_mask(8'hff), .timeout_ticks(128)) dut (
      .rst_n(rst_n), .clk(cpu), .sdram_clk(fast),
      .sd_cs_n(cs), .sd_di(mosi), .sd_sclk(sclk), .sd_do(miso),
      .sd_cd_n(removed), .sd_irq_n(1'b1), .wdata(wdata), .rdata(rdata),
      .valid(valid), .wstrb(wstrb), .addr(addr), .wait_n(wait_n),
      .irq(irq), .dram(ports[3])
   );
   for (genvar n = 1; n <= 4; n++) begin : unused_ports
      if (n != 3) begin
         assign ports[n].prio = 0;
         assign ports[n].addr = 0;
         assign ports[n].req = 0;
         assign ports[n].wd = 0;
         assign ports[n].wstrb = 0;
      end
   end
   wire [15:0] dq;
   wire cs_n, ras_n, cas_n, we_n;
   wire [1:0] dqm;
   sdram #(.port1_count(4), .cpu_port(4), .WITH_DMA_SNOOP(1)) ram (
      .rst_n(rst_n), .clk(fast), .init_tmr(rst_n), .rfsh_tmr(1'b0),
      .port1(ports), .dma(probe), .cpu_clk(cpu), .cpu_clken(1'b1),
      .sr_cs_n(cs_n), .sr_ras_n(ras_n), .sr_cas_n(cas_n), .sr_we_n(we_n),
      .sr_dqm(dqm), .sr_ba(), .sr_a(), .sr_dq(dq),
      .dirty_pg(), .dirty_stb(), .write_addr(), .write_stb(), .write_busy()
   );
   bit [31:0] memory[4096];
   bit upper_write;
   int transactions, probes, masked_writes;
   assign dq = ram.dram_d_en ? 16'hzzzz :
               ram.op_cycle <= 7 ? memory[ram.addr[13:2]][15:0] :
                                   memory[ram.addr[13:2]][31:16];
   always @(negedge fast)
     if (rst_n) begin
        if (upper_write) begin
           for (int i = 0; i < 2; i++)
             if (!dqm[i])
               memory[ram.addr[13:2]][16+i*8+:8] = dq[i*8+:8];
           upper_write = 0;
        end else if ({cs_n, ras_n, cas_n, we_n} == 4'b0100) begin
           for (int i = 0; i < 2; i++)
             if (!dqm[i])
               memory[ram.addr[13:2]][i*8+:8] = dq[i*8+:8];
           upper_write = 1;
        end
     end
   always @(posedge fast)
     if (rst_n && ports[3].start) begin
        transactions++;
        if (ports[3].wstrb != 0 && ports[3].wstrb != 15)
          masked_writes++;
     end

   bit dirty;
   int probe_delay = 3, probe_age;
   assign probe.hit = dirty && !probe.wrq;
   assign probe.rdata = 32'hd3c2b1a0;
   always @(posedge cpu)
     if (!rst_n || !probe.valid) begin
        probe_age <= 0;
        probe.ready <= 0;
     end else begin
        probe_age <= probe_age + 1;
        probe.ready <= probe_age >= probe_delay;
        if (probe.valid && probe.ready)
          probes++;
     end

   function automatic [15:0] crc16(input [15:0] c0, input byte unsigned b);
      bit [15:0] c;
      c = c0;
      for (int i = 7; i >= 0; i--)
        c = (c << 1) ^ ((c[15] ^ b[i]) ? 16'h1021 : 0);
      return c;
   endfunction
   function automatic [6:0] crc7(input [6:0] c0, input byte unsigned b);
      bit [6:0] c;
      c = c0;
      for (int i = 7; i >= 0; i--)
        c = (c << 1) ^ ((c[6] ^ b[i]) ? 7'h09 : 0);
      return c;
   endfunction
   function automatic byte unsigned pattern(input int b, input int i);
      return 8'(i * 13 + b * 37 + 8'h35);
   endfunction

   byte unsigned reply[$];
   int tags[$];
   byte unsigned outgoing = 8'hff, incoming;
   byte unsigned command[6];
   int bitno, tag = -1, cmdpos, commands, stops, fd_stops;
   int card_blocks = 2, read_blocks, written_blocks, write_pos = -1;
   int token_error = -1, crc_error = -1, reject_block = -1;
   int command_error, stop_error, response_delay = 2;
   byte unsigned reject_response = 8'h0b;
   bit silent, no_token, no_busy, stuck_busy;
   bit pio_mode = 1, check_overlap, stop_seen, stop_released, irq_watch;
   bit [15:0] write_crc;
   int source_base;
   byte unsigned pio_received[$];
   time last_edge, half_period;
   int edge_count;

   task automatic enqueue(input byte unsigned b, input int t = -1);
      reply.push_back(b);
      tags.push_back(t);
   endtask
   task automatic queue_busy;
      if (!no_busy) begin
         repeat (card_busy_delay) enqueue(8'hff);
         repeat (stuck_busy ? 2048 : 2) enqueue(0);
      end
      enqueue(8'hff, -2);
   endtask
   task automatic queue_read;
      bit [15:0] c;
      enqueue(8'hff);
      if (token_error == read_blocks) begin
         enqueue(8'h0d);
         read_blocks = card_blocks;
      end else begin
         enqueue(8'hfe);
         c = 0;
         for (int i = 0; i < 512; i++) begin
            enqueue(pattern(read_blocks, i), i);
            c = crc16(c, pattern(read_blocks, i));
         end
         enqueue(c[15:8], 512);
         enqueue(c[7:0] ^ (crc_error == read_blocks ? 8'h01 : 8'h00), 513);
         read_blocks++;
         if (crc_error == read_blocks - 1)
           read_blocks = card_blocks;
      end
   endtask

   task automatic card_byte(input byte unsigned b);
      bit [6:0] c;
      byte unsigned expected;
      if (pio_mode) begin
         pio_received.push_back(b);
      end else if (write_pos >= 0) begin
         if (write_pos < 512) begin
            expected = dirty ? (32'hd3c2b1a0 >> (((source_base +
                       written_blocks*512 + write_pos) & 3)*8)) :
                       memory[(source_base+written_blocks*512+write_pos)>>2]
                         [((source_base+written_blocks*512+write_pos)&3)*8+:8];
            assert (b === expected)
              else $fatal(1, "Write data block=%0d byte=%0d got=%h expected=%h",
                          written_blocks, write_pos, b, expected);
         end
         write_crc = crc16(write_crc, b);
         write_pos++;
         if (write_pos == 514) begin
            assert (write_crc == 0) else $fatal(1, "Write CRC mismatch");
            repeat (response_delay) enqueue(8'hff);
            enqueue(reject_block == written_blocks ? reject_response : 8'h05);
            queue_busy();
            written_blocks++;
            write_pos = -1;
         end
      end else if (cmdpos != 0 || b == 8'h52 || b == 8'h59 || b == 8'h4c) begin
         irq_watch = 1;
         if (cmdpos == 0 && b == 8'h4c && check_overlap)
           assert (tag == 508)
             else $fatal(1, "CMD12 not overlapping data byte 508, tag=%0d", tag);
         command[cmdpos] = b;
         cmdpos++;
         if (cmdpos == 6) begin
            c = 0;
            for (int i = 0; i < 5; i++) c = crc7(c, command[i]);
            assert (b == {c,1'b1})
              else $fatal(1, "CMD%0d CRC got=%h expected=%h",
                          command[0]&63, b, {c,1'b1});
            cmdpos = 0;
            commands++;
            case (command[0])
              8'h52, 8'h59: begin
                 assert ({command[1],command[2],command[3],command[4]} == 32'h12345678)
                   else $fatal(1, "Command argument/order");
                 if (!silent) begin
                    enqueue(8'hff);
                    enqueue(8'(command_error));
                    if (command[0] == 8'h52 && command_error == 0 && !no_token)
                      queue_read();
                 end
              end
              8'h4c: begin
                 stops++;
                 stop_seen = 1;
                 assert (reply.size() == 0)
                   else $fatal(1, "CMD12 ended before block CRC (%0d queued)", reply.size());
                 enqueue(8'hff); // Mandatory CMD12 stuff byte.
                 enqueue(8'(stop_error));
                 queue_busy();
              end
              default: $fatal(1, "Unexpected command");
            endcase
         end
      end else if (b == 8'hfc) begin
         write_pos = 0;
         write_crc = 0;
      end else if (b == 8'hfd) begin
         fd_stops++;
         stop_seen = 1;
         queue_busy();
      end
      if (!pio_mode && tag == 513 && read_blocks < card_blocks &&
          cmdpos == 0 && !stop_seen)
        queue_read();
      if (tag == -2 && stop_seen) begin
        stop_released = 1;
         irq_watch = 0;
      end
   endtask

   // Deliberately change MISO after rising SCLK: a rising-edge sampler sees
   // the previous bit. The falling FPGA edge must capture the intended bit.
   always @(posedge sclk)
     if (rst_n && !cs) begin
        if (bitno == 0) begin
           outgoing = reply.size() ? reply.pop_front() : 8'hff;
           tag = tags.size() ? tags.pop_front() : -1;
        end
        incoming = {incoming[6:0], mosi};
        miso <= #1 outgoing[7-bitno];
        if (bitno == 7) begin
           bitno = 0;
           card_byte(incoming);
        end else
          bitno++;
     end
   always @(sclk)
     if (rst_n && !cs) begin
        if (edge_count > 0 && half_period != 0)
          assert ($time-last_edge == half_period)
            else $fatal(1, "SPI half-period %0t expected %0t", $time-last_edge, half_period);
        last_edge = $time;
        edge_count++;
     end
   always @(posedge cs) begin
      if (rst_n && !removed && !pio_mode)
        assert (bitno == 0 && sclk === 1'b0)
          else $fatal(1, "Error/ABORT deselected card in the middle of an SPI byte");
      bitno = 0;
      miso = 1;
      irq_watch = 0;
   end
   always @(negedge cpu)
     if (rst_n && irq_watch)
       assert (!irq) else $fatal(1, "Idle IRQ asserted during DMA/card busy");

   task automatic mmio(input int a, input bit [3:0] be,
                       input bit [31:0] data, output bit [31:0] result);
      @(negedge cpu);
      addr = 5'(a); wstrb = be; wdata = data; valid = 1;
      do @(posedge cpu); while (!wait_n);
      result = rdata;
      @(negedge cpu);
      valid = 0;
      @(negedge cpu);
   endtask
   task automatic wr(input int a, input bit [31:0] d);
      bit [31:0] discard;
      mmio(a, 15, d, discard);
   endtask
   task automatic rd(input int a, output bit [31:0] d);
      mmio(a, 0, 0, d);
   endtask
   task automatic idle_spi;
      bit [31:0] d;
      do rd(0, d); while (d[16]);
      repeat (4) @(negedge cpu);
   endtask
   task automatic prepare_card;
      reply.delete(); tags.delete();
      bitno = 0; cmdpos = 0; commands = 0; stops = 0; fd_stops = 0;
      read_blocks = 0; written_blocks = 0; write_pos = -1;
      token_error = -1; crc_error = -1; reject_block = -1;
      command_error = 0; stop_error = 0; silent = 0; reject_response = 8'h0b;
      no_token = 0; no_busy = 0; stuck_busy = 0;
      stop_seen = 0; stop_released = 0; check_overlap = 0;
      pio_mode = 0; half_period = 0; edge_count = 0;
      dirty = 0; probe_delay = 3;
      wr(0, 32'h00000180);
   endtask
   task automatic start_dma(input int base, input int count, input bit writing);
      source_base = base;
      wr(1, 32'h40000000 + base);
      wr(2, 32'h12345678);
      wr(3, count);
      wr(6, writing ? 3 : 1);
   endtask
   task automatic finish_dma(input int error_code, input int blocks,
                             input bit require_stop = 1);
      bit [31:0] d, n;
      int committed;
      do rd(6, d); while (d[0]);
      assert (d[2] && d[15:8] == error_code)
        else $fatal(1, "DMA status=%h expected error=%0d", d, error_code);
      rd(7, n);
      assert (n == blocks)
        else $fatal(1, "Completed=%0d expected=%0d", n, blocks);
      if (require_stop)
        assert (stop_seen && stop_released)
          else $fatal(1, "DONE before stop/busy release");
      if (error_code)
        assert (cs !== 1'b0) else $fatal(1, "Error did not deselect card");
      assert (!probe.valid) else $fatal(1, "DONE with coherent transaction pending");
      committed = transactions;
      repeat (8) @(negedge cpu);
      assert (transactions == committed) else $fatal(1, "Memory activity after DONE");
      assert (irq) else $fatal(1, "Idle IRQ absent");
   endtask

   task automatic pio_test(input int a, input bit [31:0] d,
                           input int bytes, input time period_ns);
      bit [31:0] result;
      int before_size;
      before_size = pio_received.size();
      edge_count = 0; half_period = period_ns;
      for (int i = 0; i < bytes; i++)
        enqueue(8'(8'h96+i*19));
      wr(a, d);
      idle_spi();
      rd(12, result);
      assert (pio_received.size()-before_size == bytes)
        else $fatal(1, "Duplicate/lost MMIO transfer");
      for (int i = 0; i < bytes; i++) begin
         assert (pio_received[before_size+i] ==
                 (a & 4 ? 8'(d >> (24-i*8)) : 8'(d >> (i*8))))
           else $fatal(1, "PIO byte order a=%0d i=%0d", a, i);
         assert (8'(result >> ((bytes-1-i)*8)) == 8'(8'h96+i*19))
           else $fatal(1, "PIO receive/sampling a=%0d result=%h", a, result);
      end
      half_period = 0;
   endtask

   initial begin
      #30000000;
      $fatal(1, "Global SD test timeout");
   end
   initial begin : tests
      bit [31:0] d, c;
      bit [15:0] txcrc, rxcrc;
      bit [6:0] tx7, rx7;
      for (int i = 0; i < 4096; i++) memory[i] = 32'hcccccccc;
      repeat (5) @(negedge fast);
      rst_n = 1;
      repeat (12) @(negedge cpu);
      wr(0, 32'h00c00180); // Clear both CRCs; select, 42 MHz.
      pio_test(9, 32'h78563412, 1, 12);
      pio_test(10, 32'h78563412, 2, 12);
      pio_test(11, 32'h78563412, 4, 12);
      pio_test(15, 32'h12345678, 4, 12);
      wr(0, 32'h00000181);
      pio_test(13, 32'h96000000, 1, 24);
      wr(0, 32'h000001ff);
      pio_test(14, 32'h96340000, 2, 1536);
      begin
         int before_size;
         before_size = pio_received.size();
         edge_count = 0; half_period = 0;
         wr(15, 32'h12345678);
         wr(15, 32'h9abcdef0); // Must stall until first complete GO32.
         idle_spi();
         assert (pio_received.size() == before_size+8 &&
                 pio_received[before_size] == 8'h12 &&
                 pio_received[before_size+3] == 8'h78 &&
                 pio_received[before_size+4] == 8'h9a &&
                 pio_received[before_size+7] == 8'hf0)
           else $fatal(1, "Stalled GO32 request duplicated or lost");
      end
      wr(0, 32'h00c00180);
      pio_test(31, 32'h12345678, 4, 12);
      txcrc = 0; rxcrc = 0; tx7 = 0; rx7 = 0;
      for (int i = 0; i < 4; i++) begin
         txcrc = crc16(txcrc, 8'(32'h12345678 >> (24-i*8)));
         rxcrc = crc16(rxcrc, 8'(8'h96+i*19));
         tx7 = crc7(tx7, 8'(32'h12345678 >> (24-i*8)));
         rx7 = crc7(rx7, 8'(8'h96+i*19));
      end
      rd(5, d); rd(4, c);
      assert (d == {txcrc,8'b0,tx7,1'b1} && c == {rxcrc,8'b0,rx7,1'b1})
        else $fatal(1, "PIO CRC tx=%h rx=%h", d,c);
      rd(28,d); rd(4,c);
      assert (c == 1) else $fatal(1, "Read alias did not clear RX CRC");
      // The alias write must clear TX without clearing RX.
      pio_test(15, 32'h12345678, 4, 12);
      wr(28, 0); rd(5,d); rd(4,c);
      assert (d == 1 && c != 1) else $fatal(1, "Write alias CRC clear");
      begin
         int before_size;
         before_size = pio_received.size();
         for (int i = 0; i < 4; i++) enqueue(8'(8'h11+i));
         rd(15,d); // Return previous RX word before starting the next transfer.
         assert (d == 32'h96a9bccf) else $fatal(1, "PIO read did not return previous RX");
         idle_spi(); rd(12,d);
         assert (d == 32'h11121314 && pio_received.size() == before_size+4)
           else $fatal(1, "Read-triggered GO32 transfer");
         rd(8,d);
         assert (d == 32'h14131211) else $fatal(1, "Little-endian RX word");
         before_size = pio_received.size();
         wr(12, 32'h11223344);
         mmio(12, 4'b0100, 32'h00aa0000, d);
         rd(15,d); idle_spi();
         assert (pio_received.size() == before_size+4 &&
                 pio_received[before_size] == 8'h11 &&
                 pio_received[before_size+1] == 8'haa &&
                 pio_received[before_size+2] == 8'h33 &&
                 pio_received[before_size+3] == 8'h44)
           else $fatal(1, "Passive PIO staging/byte enables");
      end
      $display("SD PIO PASS");

      for (int offset = 0; offset < 4; offset++) begin
         prepare_card();
         check_overlap = 1;
         for (int i = 0; i < 300; i++) memory[i] = 32'hcccccccc;
         start_dma(16+offset, 2, 0);
         finish_dma(0, 2);
         for (int i = 0; i < 1032; i++) begin
            byte unsigned expected;
            expected = i >= 4+offset && i < 1028+offset ?
                       pattern((i-4-offset)/512, (i-4-offset)%512) : 8'hcc;
            assert (memory[(12+i)>>2][((12+i)&3)*8+:8] == expected)
              else $fatal(1, "Read offset=%0d byte=%0d", offset, i);
         end
         assert (stops == 1 && commands == 2 && fd_stops == 0)
           else $fatal(1, "Read command count");
         prepare_card();
         dirty = 1; // Physical SDRAM differs; every read must use cache data.
         start_dma(16+offset, 2, 1);
         finish_dma(0, 2);
         assert (written_blocks == 2 && fd_stops == 1 && stops == 0)
           else $fatal(1, "Write token/stop count");
      end
      $display("SD aligned/unaligned coherent DMA PASS");
      prepare_card();
      start_dma(19, 2, 1); finish_dma(0, 2); // Physical memory, not a dirty hit.
      prepare_card(); no_busy = 1;
      start_dma(16, 1, 1); finish_dma(0, 1);
      prepare_card(); command_error = 4;
      start_dma(16, 2, 0); finish_dma(1, 0, 0);
      prepare_card(); token_error = 1;
      start_dma(17, 2, 0); finish_dma(2, 1);
      prepare_card(); crc_error = 0;
      start_dma(18, 2, 0); finish_dma(3, 0);
      prepare_card(); crc_error = 1; check_overlap = 1;
      start_dma(19, 2, 0); finish_dma(3, 1);
      prepare_card(); reject_block = 1;
      start_dma(19, 2, 1); finish_dma(4, 1);
      assert (stops == 1 && fd_stops == 0)
        else $fatal(1, "Rejected write must use CMD12, not FD");
      prepare_card(); reject_block = 0; reject_response = 8'h0d;
      start_dma(18, 2, 1); finish_dma(4, 0);
      prepare_card(); stop_error = 4; check_overlap = 1;
      start_dma(16, 2, 0); finish_dma(9, 2);
      prepare_card(); silent = 1;
      start_dma(16, 1, 0); finish_dma(5, 0, 0);
      prepare_card(); no_token = 1;
      start_dma(16, 1, 0); finish_dma(5, 0, 0);
      prepare_card(); stuck_busy = 1;
      start_dma(16, 1, 1); finish_dma(5, 0, 0);
      prepare_card(); probe_delay = 100; start_dma(16, 1, 0);
      wait (probe.valid);
      removed = 1;
      repeat (8) begin
         rd(6, d);
         assert (d[0] && !d[2]) else $fatal(1, "Removal failed to drain memory");
      end
      finish_dma(6, 0, 0);
      removed = 0;
      repeat (8) @(negedge cpu);
      prepare_card(); silent = 1;
      start_dma(16, 1, 0);
      wait (sclk);
      removed = 1;
      finish_dma(6, 0, 0);
      removed = 0;
      repeat (8) @(negedge cpu);
      prepare_card(); probe_delay = 100;
      start_dma(17, 1, 0);
      wait (probe.valid);
      wr(6, 4);
      // Cancellation must not announce DONE while a coherent write is pending.
      repeat (8) begin
         rd(6, d);
         assert (d[0] && !d[2]) else $fatal(1, "ABORT failed to drain memory");
      end
      finish_dma(7, 0, 0);
      prepare_card(); probe_delay = 100;
      start_dma(17, 1, 1);
      wait (probe.valid);
      wr(6, 4);
      finish_dma(7, 0, 0);
      prepare_card(); probe_delay = 15000;
      start_dma(17, 1, 0);
      wait (probe.valid);
      repeat (11500) @(negedge cpu);
      rd(6,d);
      assert (d[0] && !d[2]) else $fatal(1, "Timeout failed to drain memory");
      finish_dma(5, 0, 0);
      prepare_card(); silent = 1;
      start_dma(16, 1, 0);
      wait (sclk);
      wr(6, 4);
      finish_dma(7, 0, 0);
      assert (bitno == 0) else $fatal(1, "ABORT did not finish current SPI byte");
      prepare_card(); start_dma(16, 0, 0); finish_dma(8, 0, 0);
      prepare_card(); start_dma(16, 65536, 0); finish_dma(8, 0, 0);
      prepare_card(); start_dma(32'h1ffff01, 1, 0); finish_dma(8, 0, 0);
      prepare_card(); start_dma(32'h2000000, 1, 0); finish_dma(8, 0, 0);
      prepare_card(); start_dma(32'hffffffff, 1, 0); finish_dma(8, 0, 0);
      assert (commands == 0) else $fatal(1, "Invalid descriptor issued SPI command");
      prepare_card(); check_overlap = 1;
      start_dma(19, 2, 0); finish_dma(0, 2);
      prepare_card(); check_overlap = 1;
      start_dma(32'h1fffe00, 1, 0); finish_dma(0, 1);
      assert (probes > 0 && transactions > 0 && masked_writes > 0)
        else $fatal(1, "Coherent/masked memory path was not exercised");
      $display("SDCARD PASS phase=%0d transactions=%0d probes=%0d", phase, transactions, probes);
      $finish;
   end
endmodule
