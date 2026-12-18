// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
//
// SPI flash download and SDRAM zeroing. One held word crosses from the
// flash clock to SDRAM; SCLK pauses until its coherent write commits.

module spirom (
   input rst_n,
   input rom_clk,
   input ram_clk,
   input sys_clk,
   output spi_sck,
   inout [1:0] spi_io,
   output reg spi_cs_n,
   dram_bus.dstr ram,
   output reg [31:0] cpu_rdata,
   input [31:0] cpu_wdata,
   input cpu_valid,
   input [3:0] cpu_wstrb,
   input [2:0] cpu_addr,
   output reg irq
);
   // CPU-owned descriptor, immutable from START until both engines finish.
   reg [24:2] ramstart;
   reg [31:0] romcmd;
   reg [23:2] datalen;
   reg [2:0] cmdlen;
   reg spi_dual, spi_more, write_ram;
   reg request;
   wire rom_request, ram_request, rom_done_s, ram_done_s;
   reg rom_done, ram_done;
   reg [31:0] rom_input, cpu_input;
   wire cpu_write = cpu_valid && cpu_wstrb[0] && irq;

   synchronizer request_rom (
      .rst_n(rst_n), .clk(rom_clk), .d(request), .q(rom_request)
   );
   synchronizer request_ram (
      .rst_n(rst_n), .clk(ram_clk), .d(request), .q(ram_request)
   );
   synchronizer done_rom (
      .rst_n(rst_n), .clk(sys_clk), .d(rom_done), .q(rom_done_s)
   );
   synchronizer done_ram (
      .rst_n(rst_n), .clk(sys_clk), .d(ram_done), .q(ram_done_s)
   );

   always @(negedge rst_n or posedge sys_clk)
     if (!rst_n) begin
        ramstart <= 0;
        romcmd <= 0;
        datalen <= 0;
        cmdlen <= 0;
        spi_dual <= 0;
        spi_more <= 0;
        write_ram <= 0;
        request <= 0;
        irq <= 1;
        cpu_input <= 0;
     end else begin
        if (!irq && rom_done_s == request && ram_done_s == request) begin
           cpu_input <= rom_input;
           irq <= 1;
        end
        if (cpu_write)
          case (cpu_addr)
            0: ramstart <= cpu_wdata[24:2];
            1: romcmd <= cpu_wdata;
            2: begin
               datalen <= cpu_wdata[23:2];
               cmdlen <= cpu_wdata[26:24];
               spi_dual <= cpu_wdata[27];
               spi_more <= cpu_wdata[28];
               write_ram <= cpu_wdata[29];
               request <= ~request;
               irq <= 0;
            end
            default: ;
          endcase
     end

   always_comb
     case (cpu_addr)
       0: cpu_rdata = {7'b0, ramstart, 2'b0};
       1: cpu_rdata = romcmd;
       2: cpu_rdata = {2'b0, write_ram, spi_more, spi_dual,
                      cmdlen, datalen, 2'b0};
       3: cpu_rdata = {31'b0, irq};
       4: cpu_rdata = cpu_input;
       default: cpu_rdata = 0;
     endcase

   reg [31:0] word_data;
   reg word_request, word_ack;
   wire word_request_s, word_ack_s;
   synchronizer data_request (
      .rst_n(rst_n), .clk(ram_clk), .d(word_request), .q(word_request_s)
   );
   synchronizer data_ack (
      .rst_n(rst_n), .clk(rom_clk), .d(word_ack), .q(word_ack_s)
   );

   typedef enum logic [1:0] {RAM_IDLE, RAM_WORD, RAM_WRITE, RAM_GAP} ram_state_t;
   ram_state_t ram_state;
   reg [24:2] ram_address;
   reg [23:2] ram_left;
   reg ram_from_spi;
   reg [31:0] ram_data;
   assign ram.prio = 2'd0;
   assign ram.addr = {ram_address, 2'b0};
   assign ram.wd = ram_data;
   assign ram.wstrb = 4'b1111;

   always @(negedge rst_n or posedge ram_clk)
     if (!rst_n) begin
        ram_done <= 0;
        ram_state <= RAM_IDLE;
        ram_address <= 0;
        ram_left <= 0;
        ram_from_spi <= 0;
        ram_data <= 0;
        ram.req <= 0;
        word_ack <= 0;
     end else
       case (ram_state)
         RAM_IDLE:
           if (ram_request != ram_done) begin
              ram_address <= ramstart;
              ram_left <= datalen;
              ram_from_spi <= cmdlen != 0;
              if (!write_ram || datalen == 0)
                ram_done <= ram_request;
              else
                ram_state <= RAM_WORD;
           end
         RAM_WORD:
           if (!ram_from_spi || word_request_s != word_ack) begin
              ram_data <= ram_from_spi ? word_data : 32'b0;
              ram.req <= 1;
              ram_state <= RAM_WRITE;
           end
         RAM_WRITE: begin
           if (ram.start)
             ram.req <= 0;
           if (ram.done)
             ram_state <= RAM_GAP;
         end
         RAM_GAP: begin
           if (ram_from_spi)
             word_ack <= word_request_s;
           ram_address <= ram_address + 1'b1;
           ram_left <= ram_left - 1'b1;
           if (ram_left == 1) begin
              ram_done <= ram_request;
              ram_state <= RAM_IDLE;
           end else
             ram_state <= RAM_WORD;
         end
       endcase

   typedef enum logic [2:0] {
      ROM_IDLE, ROM_SELECT, ROM_COMMAND, ROM_DATA, ROM_SHIFT, ROM_WORD,
      ROM_FINISH
   } rom_state_t;
   rom_state_t rom_state;
   reg [23:2] rom_left;
   reg [2:0] rom_cmdlen;
   reg rom_dual, rom_more, rom_to_ram;
   reg data_phase, phase_dual;
   reg [31:0] output_shift, input_shift;
   reg [5:0] launch_left, sample_left;
   reg spi_clk_en, pulse_issued, sample_pending;
   reg [1:0] input_sample;
   reg [3:0] cs_high;
   wire [31:0] received = phase_dual ?
       {input_shift[29:0], input_sample} :
       {input_shift[30:0], input_sample[1]};

   // Sample at SCLK falling, a full period after the flash launches data.
   // Shift the registered input one cycle later, including the final bit.
   always @(posedge rom_clk)
     input_sample <= spi_io;

   assign spi_io[0] = phase_dual ? 1'bz : output_shift[31];
   assign spi_io[1] = 1'bz;
   ddio_out spi_clk_buf (
      .aclr(~rst_n), .datain_h(1'b0), .datain_l(spi_clk_en),
      .outclock(rom_clk), .dataout(spi_sck)
   );

   always @(negedge rst_n or posedge rom_clk)
     if (!rst_n) begin
        rom_state <= ROM_IDLE;
        rom_done <= 0;
        rom_input <= 0;
        rom_left <= 0;
        rom_cmdlen <= 0;
        rom_dual <= 0;
        rom_more <= 0;
        rom_to_ram <= 0;
        data_phase <= 0;
        phase_dual <= 0;
        output_shift <= '1;
        input_shift <= 0;
        launch_left <= 0;
        sample_left <= 0;
        spi_clk_en <= 0;
        pulse_issued <= 0;
        sample_pending <= 0;
        spi_cs_n <= 1;
        cs_high <= 0;
        word_data <= 0;
        word_request <= 0;
     end else begin
        if (!spi_cs_n)
          cs_high <= 0;
        else if (!cs_high[3])
          cs_high <= cs_high + 1'b1;

        pulse_issued <= spi_clk_en;
        sample_pending <= pulse_issued;
        if (spi_clk_en) begin
           launch_left <= launch_left - 1'b1;
           if (launch_left == 1)
             spi_clk_en <= 0;
        end
        if (pulse_issued) begin
           output_shift <= {output_shift[30:0], 1'b1};
        end
        if (sample_pending) begin
           input_shift <= received;
           sample_left <= sample_left - 1'b1;
        end

        case (rom_state)
          ROM_IDLE:
            if (rom_request != rom_done) begin
               rom_left <= datalen;
               rom_cmdlen <= cmdlen;
               rom_dual <= spi_dual;
               rom_more <= spi_more;
               rom_to_ram <= write_ram;
               output_shift <= romcmd;
               if (cmdlen == 0)
                 rom_done <= rom_request; // Zeroing does not touch CS#.
               else
                 rom_state <= ROM_SELECT;
            end
          ROM_SELECT:
            // Eight ROM periods enforce tSHSL >= 50 ns at 134 MHz.
            if (!spi_cs_n || cs_high[3]) begin
               spi_cs_n <= 0;
               rom_state <= ROM_COMMAND;
            end
          ROM_COMMAND: begin
             phase_dual <= 0;
             data_phase <= 0;
             launch_left <= {rom_cmdlen, 3'b0};
             sample_left <= {rom_cmdlen, 3'b0};
             spi_clk_en <= 1;
             rom_state <= ROM_SHIFT;
          end
          ROM_DATA: begin
             phase_dual <= rom_dual;
             data_phase <= 1;
             launch_left <= rom_dual ? 6'd16 : 6'd32;
             sample_left <= rom_dual ? 6'd16 : 6'd32;
             spi_clk_en <= 1;
             rom_state <= ROM_SHIFT;
          end
          ROM_SHIFT:
            if (sample_pending && sample_left == 1) begin
               rom_input <= received;
               if (!data_phase)
                 rom_state <= rom_left != 0 ? ROM_DATA : ROM_FINISH;
               else begin
                  rom_left <= rom_left - 1'b1;
                  if (rom_to_ram) begin
                     word_data <= {received[7:0], received[15:8],
                                   received[23:16], received[31:24]};
                     word_request <= ~word_request;
                     rom_state <= ROM_WORD;
                  end else
                    rom_state <= rom_left == 1 ? ROM_FINISH : ROM_DATA;
               end
            end
          ROM_WORD:
            if (word_ack_s == word_request)
              rom_state <= rom_left == 0 ? ROM_FINISH : ROM_DATA;
          ROM_FINISH: begin
             spi_cs_n <= !rom_more;
             phase_dual <= 0;
             rom_done <= rom_request;
             rom_state <= ROM_IDLE;
          end
          default: rom_state <= ROM_IDLE;
        endcase
     end
endmodule
