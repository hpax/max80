// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

// Pin-level flash, coherent SDRAM (including CPU writeback/retry), and the
// real CPU bridge's instruction-cache notifications. Only the flash clock
// is asynchronous: the SDRAM arbiter requires a synchronous 3:1 CPU clock.
module spirom_test #(parameter cpu_phase = 0, parameter rom_half_ps = 3731,
                    parameter rom_phase_ps = 1137,
                    parameter flash_delay_ps = 200);
   bit clk, dram_clk, rom_clk, rst_n;
   always #5 dram_clk = ~dram_clk;
   initial begin
      #cpu_phase;
      forever #15 clk = ~clk;
   end
   initial begin
      #(rom_phase_ps * 0.001);
      forever #(rom_half_ps * 0.001) rom_clk = ~rom_clk;
   end

   dram_bus ports[1:2]();
   bus_if #(.address_bits(25), .writeable(1'b1),
            .preparable(1'b1), .probe(1'b1)) dma();
   bus_if #(.address_bits(25), .writeable(1'b1), .posted(1'b1),
            .snoop(1'b1)) mem();
   wire [24:0] write_addr;
   wire write_stb, write_busy;
   wire sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n;
   wire [1:0] sr_dqm;
   tri [15:0] sr_dq;
   wire irq, spi_sck, spi_cs_n;
   bit cpu_valid;
   bit [2:0] cpu_addr;
   bit [3:0] cpu_wstrb;
   bit [31:0] cpu_wdata;
   wire [31:0] cpu_rdata;
   tri [1:0] spi_io;

   spirom rom (
      .rst_n(rst_n), .rom_clk(rom_clk), .ram_clk(dram_clk),
      .sys_clk(clk), .spi_sck(spi_sck), .spi_io(spi_io),
      .spi_cs_n(spi_cs_n), .ram(ports[1]), .cpu_rdata(cpu_rdata),
      .cpu_wdata(cpu_wdata), .cpu_valid(cpu_valid),
      .cpu_wstrb(cpu_wstrb), .cpu_addr(cpu_addr), .irq(irq)
   );
   max80_mem_bus bridge (
      .rst_n(rst_n), .clk(clk), .clken(1'b1), .mem(mem),
      .dram(ports[2]), .write_addr(write_addr),
      .write_stb(write_stb), .write_busy(write_busy)
   );
   sdram #(.port1_count(2), .cpu_port(2), .WITH_DMA_SNOOP(1'b1)) controller (
      .rst_n(rst_n), .clk(dram_clk), .init_tmr(rst_n),
      .rfsh_tmr(1'b0), .port1(ports),
      .dma(dma), .cpu_clk(clk), .cpu_clken(1'b1),
      .sr_cs_n(sr_cs_n), .sr_ras_n(sr_ras_n),
      .sr_cas_n(sr_cas_n), .sr_we_n(sr_we_n), .sr_dqm(sr_dqm),
      .sr_ba(), .sr_a(), .sr_dq(sr_dq), .dirty_pg(), .dirty_stb(),
      .write_addr(write_addr), .write_stb(write_stb), .write_busy(write_busy)
   );

   function automatic bit [31:0] flash_word(input int n, input int seed);
      return 32'h01234567 ^ (32'(n) * 32'h1b3d579b) ^
             (32'(seed) * 32'h934de621);
   endfunction

   function automatic bit [31:0] swap_bytes(input bit [31:0] v);
      return {v[7:0], v[15:8], v[23:16], v[31:24]};
   endfunction

   bit flash_armed, flash_dual, flash_drive_dual;
   bit [31:0] flash_command;
   int command_clocks, transfer_clocks, flash_clocks, flash_seed;
   bit [1:0] flash_drive = 2'b11;
   bit [31:0] expected_input;
   int all_clocks, selections, deselections;
   realtime cs_rise_time, sck_rise_time, sck_fall_time;
   bit seen_deselect, seen_sck;
   assign spi_io[1] = flash_armed && !spi_cs_n ? flash_drive[1] : 1'bz;
   assign spi_io[0] = flash_armed && !spi_cs_n && flash_drive_dual ?
                     flash_drive[0] : 1'bz;

   function automatic bit [1:0] flash_symbol(input int clocks);
      int n, width;
      bit [31:0] v;
      if (clocks < command_clocks) begin
         v = 32'h9e37a5c3;
         return {v[31 - clocks % 32], 1'b1};
      end else begin
         width = flash_dual ? 16 : 32;
         n = clocks - command_clocks;
         v = flash_word(n / width, flash_seed);
         if (flash_dual)
           return 2'(v >> (30 - (n % width) * 2));
         else
           return {v[31 - n % width], 1'b1};
      end
   endfunction

   task automatic drive_flash;
      flash_drive_dual <= #(flash_delay_ps * 0.001)
                          flash_dual && flash_clocks >= command_clocks;
      flash_drive <= #(flash_delay_ps * 0.001) flash_symbol(flash_clocks);
   endtask

   // Model clock-to-output and board delay, including data that is not
   // valid until after the next rising SCLK edge.
   always @(negedge spi_sck or negedge spi_cs_n)
     if (rst_n && flash_armed)
        drive_flash();

   always @(negedge spi_cs_n)
     if (rst_n) begin
        assert (flash_armed && !spi_sck)
          else $fatal(1, "Unexpected flash select");
        if (seen_deselect)
          assert ($realtime - cs_rise_time >= 16.0 * rom_half_ps * 0.001 &&
                  $realtime - cs_rise_time >= 50.0)
            else $fatal(1, "CS deselect interval too short: %0.3f ns",
                        $realtime - cs_rise_time);
        selections++;
     end
   always @(posedge spi_cs_n)
     if (rst_n) begin
        assert (!spi_sck) else $fatal(1, "CS changed while SCLK high");
        cs_rise_time = $realtime;
        seen_deselect = 1;
        deselections++;
     end
   always @(negedge spi_sck)
     if (rst_n && seen_sck) begin
        assert ($realtime - sck_rise_time >= rom_half_ps * 0.001 - 0.002 &&
                $realtime - sck_rise_time <= rom_half_ps * 0.001 + 0.002)
          else $fatal(1, "Incorrect DDR SCLK high pulse width");
        sck_fall_time = $realtime;
     end
   always @(spi_io[0])
     if (rst_n && flash_armed && flash_clocks < command_clocks) begin
        #0.001;
        assert (!spi_sck) else $fatal(1, "MOSI changed while SCLK high");
     end
   always @(posedge spi_sck)
     if (rst_n) begin
        bit [1:0] symbol;
        symbol = flash_symbol(flash_clocks);
        assert (flash_armed && !spi_cs_n && !irq &&
                flash_clocks < transfer_clocks)
          else $fatal(1, "Unexpected SCLK pulse %0d/%0d", flash_clocks,
                      transfer_clocks);
        assert (rom.word_request == rom.word_ack_s)
          else $fatal(1, "SCLK advanced with an uncommitted held word");
        if (seen_sck)
          assert ($realtime - sck_fall_time >= rom_half_ps * 0.001 - 0.002)
            else $fatal(1, "Truncated SCLK low pulse");
        seen_sck = 1;
        sck_rise_time = $realtime;
        if (flash_clocks < command_clocks) begin
           assert (spi_io[0] === (flash_clocks < 32 ?
                   flash_command[31-flash_clocks] : 1'b1))
             else $fatal(1, "Command bit %0d mismatch: got %b command=%h",
                         flash_clocks, spi_io[0], flash_command);
           assert (spi_io[1] === flash_drive[1])
             else $fatal(1, "MISO contention during command");
           expected_input = {expected_input[30:0], symbol[1]};
        end else if (flash_dual) begin
           assert (spi_io === flash_drive)
             else $fatal(1, "Dual input contention/release failure: %b/%b",
                         spi_io, flash_drive);
           expected_input = {expected_input[29:0], symbol};
        end else begin
           assert (spi_io[1] === flash_drive[1])
             else $fatal(1, "MISO contention during single input");
           expected_input = {expected_input[30:0], symbol[1]};
        end
        flash_clocks++;
        all_clocks++;
     end

   bit [31:0] expected_data[1024], physical_data[2048], memory[8192];
   bit [24:0] expected_addr[1024], physical_addr[2048];
   int expected_writes, committed_writes, accepted_writes;
   int physical_writes, snoops, probe_completions, probes, tests;
   bit second_half;
   bit [31:0] last_input;
   bit transaction_active;

   assign sr_dq = controller.dram_d_en ? 16'hzzzz :
                  controller.op_cycle <= 7 ?
                  memory[controller.addr[14:2]][15:0] :
                  memory[controller.addr[14:2]][31:16];

   bit dirty_mode, dirty_done, probe_hold, probe_started;
   bit [24:0] probe_address;
   bit [31:0] probe_data;
   bit [3:0] probe_lanes;
   int probe_delay = 2, probe_age, cpu_writebacks;
   localparam bit [31:0] dirty_word = 32'hf1e2d3c4;
   assign mem.wrq = 1'b1;
   assign mem.wbe = 4'b1111;
   assign mem.wdata = dirty_word;
   assign dma.hit = dirty_mode;
   assign dma.rdata = dirty_word;

   // A blocked dirty-cache probe needs a CPU writeback to finish first.
   // This exercises real CPU draining and the ROM write's physical retry,
   // rather than merely extending the SDRAM ready signal.
   always @(posedge clk)
     if (!rst_n) begin
        dma.ready <= 0;
        probe_started <= 0;
        probe_age <= 0;
        dirty_done <= 0;
        mem.valid <= 0;
        mem.a <= 0;
     end else begin
        dma.ready <= 0;
        if (mem.valid && mem.ready) begin
           mem.valid <= 0;
           dirty_done <= 1;
           cpu_writebacks++;
        end
        if (!dma.valid) begin
           probe_started <= 0;
           probe_age <= 0;
        end else if (!probe_started) begin
           probe_started <= 1;
           probe_address <= dma.a;
           probe_data <= dma.wdata;
           probe_lanes <= dma.wbe;
           probes++;
           assert (dma.wrq && dma.wbe == 4'b1111 &&
                   committed_writes < expected_writes &&
                   dma.a == expected_addr[committed_writes] &&
                   dma.wdata === expected_data[committed_writes])
             else $fatal(1, "Incorrect coherent ROM write probe");
           if (dirty_mode && !dirty_done) begin
              mem.a <= dma.a;
              mem.valid <= 1;
           end
        end else begin
           assert (dma.a == probe_address && dma.wdata === probe_data &&
                   dma.wbe == probe_lanes && dma.wrq)
             else $fatal(1, "Probe payload changed while blocked");
           probe_age <= probe_age + 1;
           if (!probe_hold && probe_age >= probe_delay &&
               (!dirty_mode || dirty_done))
             dma.ready <= 1;
           if (dma.ready)
             probe_completions++;
        end
     end

   always @(posedge dram_clk)
     if (rst_n) begin
        if (write_stb) begin
           assert (accepted_writes < 2048)
             else $fatal(1, "Physical write scoreboard overflow");
           if (controller.coherent.arbiter.physical_port[2]) begin
              assert (dirty_mode && write_addr == probe_address &&
                      controller.p1.wd === dirty_word)
                else $fatal(1, "Unexpected CPU writeback");
              physical_data[accepted_writes] = dirty_word;
           end else begin
              assert (write_busy && committed_writes < expected_writes &&
                      write_addr == expected_addr[committed_writes] &&
                      controller.p1.wd === expected_data[committed_writes] &&
                      controller.p1.wstrb == 4'b1111)
                else $fatal(1, "Incorrect, reordered, or duplicate ROM payload");
              physical_data[accepted_writes] = expected_data[committed_writes];
           end
           physical_addr[accepted_writes] = write_addr;
           accepted_writes++;
        end
        if (ports[1].done) begin
           assert (committed_writes < expected_writes &&
                   ports[1].addr == expected_addr[committed_writes] &&
                   ports[1].wd === expected_data[committed_writes] &&
                   controller.coherent.arbiter.probe_done_q &&
                   !probe_hold && physical_writes == accepted_writes)
             else $fatal(1, "ROM acknowledged before physical/coherent commit");
           committed_writes++;
        end
     end

   always @(negedge dram_clk)
     if (rst_n) begin
        if (second_half) begin
           assert (sr_dqm == 2'b00 &&
                   sr_dq === physical_data[physical_writes][31:16])
             else $fatal(1, "Incorrect upper halfword at SDRAM pins");
           memory[physical_addr[physical_writes][14:2]][31:16] = sr_dq;
           physical_writes++;
           second_half = 0;
        end else if ({sr_cs_n, sr_ras_n, sr_cas_n, sr_we_n} == 4'b0100) begin
           assert (physical_writes < accepted_writes && sr_dqm == 2'b00 &&
                   sr_dq === physical_data[physical_writes][15:0])
             else $fatal(1, "Incorrect lower halfword at SDRAM pins");
           memory[physical_addr[physical_writes][14:2]][15:0] = sr_dq;
           second_half = 1;
        end
     end

   always @(posedge clk)
     if (rst_n && mem.inval) begin
        assert (snoops < accepted_writes && mem.a_in == physical_addr[snoops])
          else $fatal(1, "Lost, duplicate, or reordered instruction-cache snoop");
        snoops++;
     end

   bit held;
   bit [31:0] held_word;
   always @(posedge rom_clk)
     if (!rst_n)
       held = 0;
     else begin
        #0.001;
        if (rom.word_request != rom.word_ack_s) begin
           if (held)
             assert (rom.word_data === held_word)
               else $fatal(1, "Held CDC word changed before acknowledgement");
           held_word = rom.word_data;
           held = 1;
        end else
          held = 0;
     end
   always @(posedge clk)
     if (rst_n && transaction_active) begin
        #0.001;
        if (!irq && cpu_addr == 4)
          assert (cpu_rdata === last_input)
            else $fatal(1, "CPU input readback changed before completion");
        if (irq)
          assert (committed_writes == expected_writes)
            else $fatal(1, "IRQ preceded the final coherent write commit");
     end

   task automatic cpu_write(input bit [2:0] addr, input bit [31:0] data,
                            input bit [3:0] lanes = 4'b1111);
      @(negedge clk);
      cpu_addr = addr;
      cpu_wdata = data;
      cpu_wstrb = lanes;
      cpu_valid = 1;
      @(posedge clk);
      #0.001;
      if (addr == 2 && lanes[0])
        assert (!irq) else $fatal(1, "START did not lower IRQ on its CPU edge");
      @(negedge clk);
      cpu_valid = 0;
      cpu_wstrb = 0;
   endtask

   task automatic cpu_read(input bit [2:0] addr, input bit [31:0] expected);
      cpu_addr = addr;
      #0.001;
      assert (cpu_rdata === expected)
        else $fatal(1, "CPU register %0d got %h expected %h",
                    addr, cpu_rdata, expected);
   endtask

   task automatic start_transfer(input int cmdbytes, input int words,
                                 input bit dual, input bit more,
                                 input bit write_ram, input bit [24:0] addr,
                                 input bit [31:0] command,
                                 input int seed, input bit [1:0] lowbits = 0);
      bit [31:0] descriptor;
      assert (irq && !transaction_active)
        else $fatal(1, "Test attempted overlapping transfers");
      descriptor = (32'(write_ram) << 29) | (32'(more) << 28) |
               (32'(dual) << 27) | (32'(cmdbytes) << 24) |
               32'(words * 4) | 32'(lowbits);
      for (int i = 0; i < (write_ram ? words : 0); i++) begin
         expected_addr[expected_writes] = (addr & 25'h1fffffc) + 25'(i * 4);
         expected_data[expected_writes] =
           cmdbytes != 0 ? swap_bytes(flash_word(i, seed)) : 0;
         expected_writes++;
      end
      flash_command = command;
      flash_dual = dual;
      command_clocks = cmdbytes * 8;
      transfer_clocks = cmdbytes ? command_clocks + words * (dual ? 16 : 32) : 0;
      flash_clocks = 0;
      flash_seed = seed;
      flash_armed = 1;
      drive_flash();
      cpu_write(0, {7'b0, addr});
      cpu_write(1, command);
      cpu_read(0, {7'b0, addr & 25'h1fffffc});
      cpu_read(1, command);
      cpu_write(2, descriptor);
      transaction_active = 1;
      cpu_read(2, descriptor & 32'h3ffffffc);
      cpu_read(3, 0);
      cpu_addr = 4;
   endtask

   task automatic finish_transfer(input bit more, input bit no_command = 0,
                                  input bit previous_cs = 1);
      wait (irq);
      #0.001;
      assert (flash_clocks == transfer_clocks &&
              committed_writes == expected_writes)
        else $fatal(1, "Incomplete transfer clocks=%0d/%0d commits=%0d/%0d",
                    flash_clocks, transfer_clocks,
                    committed_writes, expected_writes);
      assert (spi_cs_n == (no_command ? previous_cs : !more) && !spi_sck)
        else $fatal(1, "Incorrect final CS/SCLK");
      cpu_read(4, expected_input);
      cpu_read(3, 1);
      last_input = expected_input;
      transaction_active = 0;
      flash_armed = 0;
      repeat (5) @(negedge clk);
      assert (physical_writes == accepted_writes && snoops == accepted_writes)
        else $fatal(1, "Lost physical writes or icache snoops: %0d/%0d/%0d",
                    physical_writes, accepted_writes, snoops);
      for (int i = 0; i < expected_writes; i++)
        assert (memory[expected_addr[i][14:2]] === expected_data[i])
          else $fatal(1, "Final SDRAM word/endian/order mismatch at %h",
                      expected_addr[i]);
      tests++;
   endtask

   task automatic transfer(input int cmdbytes, input int words,
                           input bit dual, input bit more,
                           input bit write_ram, input bit [24:0] addr,
                           input bit [31:0] command, input int seed,
                           input bit [1:0] lowbits = 0);
      bit previous_cs;
      previous_cs = spi_cs_n;
      start_transfer(cmdbytes, words, dual, more, write_ram, addr,
                     command, seed, lowbits);
      finish_transfer(more, cmdbytes == 0, previous_cs);
   endtask

   task automatic reset_test;
      @(negedge clk);
      rst_n = 0;
      cpu_valid = 0;
      cpu_wstrb = 0;
      flash_armed = 0;
      transaction_active = 0;
      probe_hold = 0;
      dirty_mode = 0;
      repeat (4) @(negedge clk);
      assert (irq && spi_cs_n && !spi_sck)
        else $fatal(1, "Reset failed to stop an in-flight transfer");
      expected_writes = 0;
      committed_writes = 0;
      accepted_writes = 0;
      physical_writes = 0;
      snoops = 0;
      probes = 0;
      probe_completions = 0;
      second_half = 0;
      expected_input = 0;
      last_input = 0;
      seen_deselect = 0;
      seen_sck = 0;
      rst_n = 1;
      repeat (4) @(negedge clk);
      cpu_read(0, 0);
      cpu_read(1, 0);
      cpu_read(2, 0);
      cpu_read(3, 1);
      cpu_read(4, 0);
   endtask

   initial begin : regression
      int old_selects, old_deselects, before_clocks, before_commits;
      bit [31:0] saved_config;
      reset_test();

      // Abort with a fully captured word held behind a blocked coherent
      // probe. A new request after reset must not inherit its toggle/data.
      probe_hold = 1;
      start_transfer(1, 2, 1, 0, 1, 25'h0800, 32'h3b000000, 71);
      wait (dma.valid);
      repeat (8) @(negedge clk);
      assert (!irq && !spi_sck && !spi_cs_n && committed_writes == 0)
        else $fatal(1, "Pending transfer did not remain blocked");
      reset_test();

      // No lane zero means no side effects, even when another lane is set.
      cpu_write(0, 32'hffffffff, 4'b1110);
      cpu_write(1, 32'hffffffff, 4'b0010);
      cpu_write(2, 32'h3fffffff, 4'b1000);
      cpu_read(0, 0);
      cpu_read(1, 0);
      cpu_read(2, 0);
      cpu_read(3, 1);
      transfer(0, 0, 0, 0, 0, 0, 0, 0);
      transfer(0, 0, 1, 1, 1, 25'h1007, 32'hffffffff, 0, 3);
      transfer(0, 1, 0, 0, 1, 25'h1007, 0, 0, 3);
      transfer(0, 3, 1, 1, 1, 25'h1ffc, 0, 0);
      transfer(0, 64, 0, 0, 1, 25'h2400, 0, 0);
      transfer(0, 7, 0, 0, 0, 25'h2800, 0, 0);

      // PIO retains the continuous 32-bit input shifter, with the most
      // recent response right aligned (including 5..7-byte command padding).
      for (int n = 1; n <= 7; n++)
        transfer(n, 0, n[0], 0, 0, 0, 32'h96a53c81, n);
      transfer(1, 1, 0, 0, 1, 25'h3004, 32'h03000000, 13);
      transfer(4, 5, 0, 0, 1, 25'h3ffc, 32'h03a5c39e, 21, 3);
      transfer(1, 1, 1, 0, 1, 25'h4800, 32'h3b000000, 34);
      transfer(5, 64, 1, 0, 1, 25'h5000, 32'hbba5c39e, 55);
      transfer(2, 3, 0, 0, 0, 0, 32'h9f810000, 8);
      transfer(3, 5, 1, 0, 0, 0, 32'h3ba5c300, 9);

      // Preserve CS across RAM, zero-length/no-op and zeroing requests,
      // then resume directly with single-wire PIO.
      old_selects = selections;
      old_deselects = deselections;
      transfer(4, 2, 1, 1, 1, 25'h6000, 32'hbba5c39e, 61);
      transfer(0, 0, 0, 0, 0, 0, 0, 0);
      transfer(0, 2, 0, 0, 1, 25'h6100, 0, 0);
      transfer(1, 0, 0, 1, 0, 0, 32'h06000000, 0);
      transfer(2, 0, 0, 0, 0, 0, 32'h05ff0000, 0);
      assert (selections == old_selects + 1 && deselections == old_deselects + 1)
        else $fatal(1, "MORE transaction spuriously toggled CS");
      transfer(1, 0, 0, 0, 0, 0, 32'h9f000000, 0);

      // Stall the first and final coherent commit of a multiword download.
      // Busy MMIO writes must not alter any descriptor or request toggle.
      probe_hold = 1;
      start_transfer(4, 2, 1, 0, 1, 25'h6400, 32'hbba5c39e, 77);
      saved_config = 32'h2c000008;
      wait (dma.valid);
      before_clocks = flash_clocks;
      before_commits = committed_writes;
      cpu_write(0, 32'h00007000);
      cpu_write(1, 32'hdeadbeef);
      cpu_write(2, 32'h21000040);
      cpu_read(0, 32'h00006400);
      cpu_read(1, 32'hbba5c39e);
      cpu_read(2, saved_config);
      cpu_write(3, 32'hffffffff);
      cpu_write(4, 32'hffffffff);
      cpu_addr = 4;
      repeat (16) @(negedge clk);
      assert (!irq && !spi_sck && !spi_cs_n &&
              flash_clocks == before_clocks && committed_writes == before_commits)
        else $fatal(1, "First held word advanced before coherent commit");
      probe_hold = 0;
      wait (!dma.valid);
      wait (dma.valid);
      probe_hold = 1;
      before_clocks = flash_clocks;
      before_commits = committed_writes;
      repeat (16) @(negedge clk);
      assert (!irq && !spi_sck && !spi_cs_n &&
              flash_clocks == before_clocks && committed_writes == before_commits)
        else $fatal(1, "Final IRQ/CS/clock completed before coherent commit");
      probe_hold = 0;
      finish_transfer(0);

      dirty_mode = 1;
      probe_delay = 12;
      before_commits = accepted_writes;
      transfer(3, 3, 0, 0, 1, 25'h6800, 32'h03a53c00, 88);
      assert (cpu_writebacks == 1 && accepted_writes >= before_commits + 5)
        else $fatal(1, "Dirty-cache CPU writeback did not force DMA retry");
      assert (tests == 27 && probes == expected_writes &&
              probe_completions == expected_writes)
        else $fatal(1, "Regression/probe coverage incomplete: tests=%0d probes=%0d completions=%0d writes=%0d",
                    tests, probes, probe_completions, expected_writes);
      $display("SPIROM PASS cpu_phase=%0d rom_half_ps=%0d: %0d tests, %0d SPI clocks, %0d coherent writes, %0d physical writes, %0d icache snoops",
               cpu_phase, rom_half_ps, tests, all_clocks,
               committed_writes, physical_writes, snoops);
      $finish;
   end

   initial begin
      #2000000;
      $fatal(1, "SPIROM timeout tests=%0d irq=%b clocks=%0d/%0d commits=%0d/%0d probes=%0d",
             tests, irq, flash_clocks, transfer_clocks,
             committed_writes, expected_writes, probes);
   end
endmodule
