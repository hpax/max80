// Copyright 2003-2021 H. Peter Anvin - All Rights Reserved
// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
//
// SD SPI controller. Retains the MAX80 programmed-I/O register interface.
// Distributed under the GNU GPL, version 2 or (at your option) any later
// version, like the original 2003-2021 MAX80 SD controller.

module sdcard #(
   parameter with_crc7 = 1'b1,
   parameter [6:0] crc7_poly = 7'h09,
   parameter with_crc16 = 1'b1,
   parameter [15:0] crc16_poly = 16'h1021,
   parameter [7:0] with_irq_mask = 8'h00,
   parameter timeout_ticks = 655360
) (
   input rst_n,
   input clk,                         // CPU clock
   input sdram_clk,
   output sd_cs_n, sd_di, sd_sclk,
   input sd_do, sd_cd_n, sd_irq_n,
   input [31:0] wdata,
   output reg [31:0] rdata,
   input valid,
   input [3:0] wstrb,
   input [4:0] addr,
   output wait_n, irq,
   dram_bus.dstr dram
);
   // A held-payload mailbox keeps all register side effects in the SD
   // domain. Neither an MMIO strobe nor a completion pulse crosses clocks.
   reg request, pending, response_ready;
   reg [4:0] request_addr;
   reg [3:0] request_wstrb;
   reg [31:0] request_data;
   reg acknowledge;
   reg request_accept, request_idle;
   reg [31:0] response_data;
   reg [1:0] acknowledge_q, request_q, irq_q;
   wire irq_sd;

   assign wait_n = ~valid | response_ready;
   assign irq = irq_q[1] & ~pending & ~(response_ready & valid);

   always @(negedge rst_n or posedge clk)
     if (!rst_n) begin
        request <= 0;
        pending <= 0;
        response_ready <= 0;
        request_addr <= 0;
        request_wstrb <= 0;
        request_data <= 0;
        acknowledge_q <= 0;
        irq_q <= 0;
        rdata <= 0;
     end else begin
        acknowledge_q <= {acknowledge_q[0], acknowledge};
        irq_q <= {irq_q[0], irq_sd};
        if (response_ready && !valid)
          response_ready <= 0;
        if (valid && !pending && !response_ready) begin
           request_addr <= addr;
           request_wstrb <= wstrb;
           request_data <= wdata;
           request <= ~request;
           pending <= 1;
        end
        if (pending && acknowledge_q[1] == request) begin
           rdata <= response_data;
           response_ready <= 1;
           pending <= 0;
        end
     end

   always @(negedge rst_n or posedge sdram_clk)
     if (!rst_n)
       request_q <= 0;
     else
       request_q <= {request_q[0], request};

   reg [1:0] cd_q, ext_q;
   always @(negedge rst_n or posedge sdram_clk)
     if (!rst_n) begin
        cd_q <= 2'b11;
        ext_q <= 2'b11;
     end else begin
        cd_q <= {cd_q[0], sd_cd_n};
        ext_q <= {ext_q[0], sd_irq_n};
     end

   reg [6:0] divider;
   reg selected;
   reg [7:0] irq_enable;
   reg pio_start;
   reg [31:0] pio_tx;
   reg [5:0] pio_bits;
   reg [1:0] pio_clear;
   wire spi_busy, spi_done, spi_clock, spi_mosi;
   wire [31:0] spi_rx;
   wire [6:0] crc7_rx, crc7_tx;
   wire [15:0] crc16_rx, crc16_tx;
   reg spi_launch;
   reg [31:0] spi_transmit;
   reg [5:0] spi_length;
   reg [1:0] spi_crc_clear;

   reg [31:0] dma_address, dma_argument, dma_count;
   reg dma_go, dma_write, dma_abort;
   wire dma_active, dma_done, dma_deselect, dma_spi_start;
   wire [7:0] dma_error, dma_spi_tx;
   wire [15:0] dma_completed;
   wire [1:0] dma_spi_clear;
   wire busy = spi_busy | pio_start | spi_launch | dma_active | dma_go;
   wire [7:0] irq_status =
       {5'b0, ~ext_q[1], ~cd_q[1], ~busy} & with_irq_mask;
   assign irq_sd = |(irq_status & irq_enable);

   assign sd_cs_n = sd_cd_n ? 1'bz : ~selected;
   assign sd_sclk = sd_cd_n ? 1'bz : spi_clock;
   assign sd_di = sd_cd_n ? 1'bz : spi_mosi;

   always @(negedge rst_n or posedge sdram_clk)
     if (!rst_n) begin
        spi_launch <= 0;
        spi_transmit <= '1;
        spi_length <= 8;
        spi_crc_clear <= 0;
     end else begin
        spi_launch <= dma_active ? dma_spi_start : pio_start;
        spi_transmit <= dma_active ? {dma_spi_tx, 24'hffffff} : pio_tx;
        spi_length <= dma_active ? 6'd8 : pio_bits;
        spi_crc_clear <= dma_active ? dma_spi_clear : pio_clear;
     end

   sdcard_spi #(.crc7_poly(crc7_poly), .crc16_poly(crc16_poly)) spi (
      .rst_n(rst_n), .clk(sdram_clk), .divider(divider),
      .start(spi_launch), .tx(spi_transmit), .bits(spi_length),
      .clear_crc(spi_crc_clear),
      .busy(spi_busy), .done(spi_done), .rx(spi_rx),
      .crc7_rx(crc7_rx), .crc7_tx(crc7_tx),
      .crc16_rx(crc16_rx), .crc16_tx(crc16_tx),
      .sclk(spi_clock), .mosi(spi_mosi), .miso(sd_do)
   );

   sdcard_dma #(.timeout_ticks(timeout_ticks)) dma (
      .rst_n(rst_n), .clk(sdram_clk), .present(~cd_q[1]),
      .go(dma_go), .write_data(dma_write), .abort(dma_abort),
      .address(dma_address), .argument(dma_argument), .count(dma_count),
      .active(dma_active), .done(dma_done), .error(dma_error),
      .completed(dma_completed), .deselect(dma_deselect),
      .spi_start(dma_spi_start), .spi_tx(dma_spi_tx),
      .spi_clear(dma_spi_clear), .spi_done(spi_done),
      .spi_rx(spi_rx[7:0]), .spi_crc7(crc7_tx), .dram(dram)
   );

   function automatic [31:0] merge_bytes(input [31:0] old_data,
                                          input [31:0] new_data,
                                          input [3:0] enables);
      for (int i = 0; i < 4; i++)
        merge_bytes[i*8+:8] = enables[i] ? new_data[i*8+:8] : old_data[i*8+:8];
   endfunction

   wire blocking_access = request_addr[3] ||
                           request_addr == 4 || request_addr == 5;
   always @(negedge rst_n or posedge sdram_clk)
     if (!rst_n) begin
        acknowledge <= 0;
        request_accept <= 0;
        request_idle <= 0;
        response_data <= 0;
        divider <= 127;
        selected <= 0;
        irq_enable <= 0;
        pio_start <= 0;
        pio_tx <= '1;
        pio_bits <= 8;
        pio_clear <= 3;
        dma_address <= 0;
        dma_argument <= 0;
        dma_count <= 0;
        dma_go <= 0;
        dma_write <= 0;
        dma_abort <= 0;
     end else begin
        pio_start <= 0;
        pio_clear <= 0;
        dma_go <= 0;
        dma_abort <= 0;
        request_accept <= 0;
        if (spi_done)
          pio_tx <= '1;
        if (dma_deselect)
          selected <= 0;
        if (request_q[1] != acknowledge && !request_accept &&
            (!blocking_access || !busy)) begin
           request_accept <= 1;
           request_idle <= !busy;
        end
        if (request_accept) begin
           acknowledge <= request_q[1];
           response_data <= 0;
           case (request_addr)
             0: begin
                response_data <= {irq_status, 7'b0, busy,
                                  irq_enable, selected, divider};
                if (request_wstrb[0] && request_idle)
                  {selected, divider} <= request_data[7:0];
                if (request_wstrb[1])
                  irq_enable <= request_data[15:8] & with_irq_mask;
                if (request_wstrb[2] && request_idle)
                  pio_clear <= request_data[23:22];
             end
             1: begin
                response_data <= dma_address;
                if (request_idle)
                  dma_address <= merge_bytes(dma_address, request_data, request_wstrb);
             end
             2: begin
                response_data <= dma_argument;
                if (request_idle)
                  dma_argument <= merge_bytes(dma_argument, request_data, request_wstrb);
             end
             3: begin
                response_data <= dma_count;
                if (request_idle)
                  dma_count <= merge_bytes(dma_count, request_data, request_wstrb);
             end
             4: response_data <= {with_crc16 ? crc16_rx : 16'b0,
                                 8'b0, with_crc7 ? {crc7_rx, 1'b1} : 8'b0};
             5: response_data <= {with_crc16 ? crc16_tx : 16'b0,
                                 8'b0, with_crc7 ? {crc7_tx, 1'b1} : 8'b0};
             6: begin
                response_data <= {16'b0, dma_error, 5'b0,
                                  dma_done, dma_write, dma_active | dma_go};
                if (request_wstrb[0]) begin
                   dma_abort <= request_data[2];
                   if (request_data[0] && request_idle) begin
                      dma_write <= request_data[1];
                      dma_go <= 1;
                   end
                end
             end
             7: response_data <= {16'b0, dma_completed};
             default:
               if (request_addr[3]) begin
                  response_data <= request_addr[2] ? spi_rx :
                      {spi_rx[7:0], spi_rx[15:8], spi_rx[23:16], spi_rx[31:24]};
                  for (int i = 0; i < 4; i++)
                    if (request_wstrb[i])
                      if (request_addr[2])
                        pio_tx[i*8+:8] <= request_data[i*8+:8];
                      else
                        pio_tx[(3-i)*8+:8] <= request_data[i*8+:8];
                  if (request_addr[4])
                    pio_clear <= |request_wstrb ? 2'b10 : 2'b01;
                  if (request_addr[1:0] != 0) begin
                     pio_start <= 1;
                     case (request_addr[1:0])
                       1: pio_bits <= 8;
                       2: pio_bits <= 16;
                       3: pio_bits <= 32;
                     endcase
                  end
               end
           endcase
        end
     end
endmodule

module sdcard_spi #(
   parameter [6:0] crc7_poly = 7'h09,
   parameter [15:0] crc16_poly = 16'h1021
) (
   input rst_n, clk,
   input [6:0] divider,
   input start,
   input [31:0] tx,
   input [5:0] bits,
   input [1:0] clear_crc,
   output reg busy, done,
   output reg [31:0] rx,
   output reg [6:0] crc7_rx, crc7_tx,
   output reg [15:0] crc16_rx, crc16_tx,
   output reg sclk,
   output mosi,
   input miso
);
   reg [31:0] tx_shift, rx_shift;
   reg [5:0] left;
   reg [7:0] half_count;
   reg half_strobe, last_bit;
   wire [7:0] half_reload = {divider, 1'b1};
   assign mosi = tx_shift[31];

   always @(negedge rst_n or posedge clk)
     if (!rst_n) begin
        busy <= 0;
        done <= 0;
        sclk <= 0;
        tx_shift <= '1;
        rx_shift <= '1;
        rx <= '1;
        left <= 0;
        half_count <= 0;
        half_strobe <= 0;
        last_bit <= 0;
        crc7_rx <= 0;
        crc7_tx <= 0;
        crc16_rx <= 0;
        crc16_tx <= 0;
     end else begin
        done <= 0;
        half_strobe <= busy && half_count == 1;
        last_bit <= left == 1;
        if (clear_crc[0]) begin
           crc7_rx <= 0;
           crc16_rx <= 0;
        end
        if (clear_crc[1]) begin
           crc7_tx <= 0;
           crc16_tx <= 0;
        end
        if (start && !busy) begin
           tx_shift <= tx;
           left <= bits;
           half_count <= half_reload;
           busy <= 1;
        end else if (busy) begin
           if (half_count != 0)
             half_count <= half_count - 1'b1;
           if (half_strobe) begin
              half_count <= half_reload;
              sclk <= ~sclk;
              // Board delays favor sampling the old card bit at the
              // same FPGA edge which launches falling SCLK and MOSI.
              if (sclk) begin
                 tx_shift <= {tx_shift[30:0], 1'b1};
                 rx_shift <= {rx_shift[30:0], miso};
                 crc7_rx <= {crc7_rx[5:0], 1'b0} ^
                            ({7{miso ^ crc7_rx[6]}} & crc7_poly);
                 crc7_tx <= {crc7_tx[5:0], 1'b0} ^
                            ({7{mosi ^ crc7_tx[6]}} & crc7_poly);
                 crc16_rx <= {crc16_rx[14:0], 1'b0} ^
                             ({16{miso ^ crc16_rx[15]}} & crc16_poly);
                 crc16_tx <= {crc16_tx[14:0], 1'b0} ^
                             ({16{mosi ^ crc16_tx[15]}} & crc16_poly);
                 left <= left - 1'b1;
                 if (last_bit) begin
                    rx <= {rx_shift[30:0], miso};
                    busy <= 0;
                    done <= 1;
                 end
              end
           end
        end
     end
endmodule

module sdcard_dma #(parameter timeout_ticks = 655360) (
   input rst_n, clk, present, go, write_data, abort,
   input [31:0] address, argument, count,
   output reg active, done,
   output reg [7:0] error,
   output reg [15:0] completed,
   output reg deselect, spi_start,
   output reg [7:0] spi_tx,
   output reg [1:0] spi_clear,
   input spi_done,
   input [7:0] spi_rx,
   input [6:0] spi_crc7,
   dram_bus.dstr dram
);
   typedef enum int unsigned {
      IDLE, VALIDATE, COMMAND, COMMAND_NEXT, R1, R1_CHECK,
      READ_TOKEN, READ_TOKEN_CHECK, READ_BYTE, READ_CHECK, READ_ADVANCE, READ_END,
      WRITE_GAP, WRITE_TOKEN, WRITE_LOAD, WRITE_BYTE, WRITE_ADVANCE,
      WRITE_CRC_HI, WRITE_CRC_LO, WRITE_RESPONSE, WRITE_RESPONSE_CHECK,
      WRITE_STOP, STOP_COMMAND, STOP_COMMAND_NEXT, STOP_STUFF,
      STOP_R1, STOP_R1_CHECK, BUSY_INIT, BUSY_BYTE, BUSY_CHECK, WRITE_COMPLETE,
      MEMORY_START, MEMORY_WAIT, MEMORY_DROP, SPI_WAIT, FINISH
   } state_id_t;
   typedef logic [FINISH:0] state_t;
   state_t state, after_spi, after_memory;
   reg direction, cancelled, accepted, busy_seen;
   reg [1:0] busy_action; // 0: write block, 1: stop token/command
   reg [3:0] busy_grace;
   reg [31:0] pointer;
   reg [15:0] remaining, remaining_minus;
   reg last_sector;
   reg [39:0] command;
   reg [2:0] command_index;
   reg [9:0] byte_index;
   reg [7:0] received;
   reg [15:0] data_crc;
   reg cache_valid;
   reg [31:0] cache_word, packed_word;
   reg [7:0] write_byte;
   reg [3:0] packed_mask;
   reg memory_valid;
   wire memory_ready;
   reg [24:0] memory_address;
   reg [31:0] memory_data;
   reg [3:0] memory_mask;
   wire [31:0] memory_read;
   reg [7:0] tick;
   reg [19:0] watchdog, watchdog_minus;
   reg renew_watchdog, watchdog_expired;
   reg [32:0] range_end_q;
   reg invalid_descriptor;
   reg [7:0] error_event;
   wire [32:0] range_end = {8'b0, address[24:0]} +
                           {8'b0, count[15:0], 9'b0};

   // Stage returned payload and control together, outside the coherent
   // arbiter's response mux. Acceptance and write commitment remain its
   // responsibility; the SD engine only sees them one cycle later.
   dram_bus memory_bus();
   assign memory_bus.clk = dram.clk;
   assign memory_bus.rst_n = dram.rst_n;
   assign dram.prio = memory_bus.prio;
   assign dram.addr = memory_bus.addr;
   assign dram.wd = memory_bus.wd;
   assign dram.wstrb = memory_bus.wstrb;
   always @(negedge rst_n or posedge clk)
     if (!rst_n) begin
        dram.req <= 0;
        memory_bus.start <= 0;
        memory_bus.wrack <= 0;
        memory_bus.done <= 0;
        memory_bus.rstrb <= 0;
        memory_bus.rd <= 0;
        memory_bus.addr0 <= 0;
     end else begin
        dram.req <= memory_bus.req;
        memory_bus.start <= dram.start;
        memory_bus.wrack <= dram.wrack;
        memory_bus.done <= dram.done;
        memory_bus.rstrb <= dram.rstrb;
        memory_bus.rd <= dram.rd;
        memory_bus.addr0 <= dram.addr0;
     end

   dram_port #(32) port (
      .bus(memory_bus), .prio(2'd0), .addr(memory_address),
      .rd(memory_read), .valid(memory_valid), .ready(memory_ready),
      .wd(memory_data), .wstrb(memory_mask)
   );

   function automatic [15:0] crc_byte(input [15:0] crc, input [7:0] data);
      reg [15:0] c;
      c = crc;
      for (int i = 7; i >= 0; i--)
        c = {c[14:0], 1'b0} ^ ({16{c[15] ^ data[i]}} & 16'h1021);
      return c;
   endfunction

   function automatic [7:0] stop_byte(input [2:0] index);
      case (index)
        0: return 8'h4c;
        5: return 8'h61;
        default: return 8'h00;
      endcase
   endfunction

   function automatic state_t state_bit(input state_id_t id);
      return state_t'(1) << id;
   endfunction

   task automatic transfer(input [7:0] data, input state_id_t next_state);
      spi_tx <= data;
      spi_start <= 1;
      after_spi <= state_bit(next_state);
      state <= state_bit(SPI_WAIT);
   endtask

   // Precompute the decrement between timer ticks, keeping the carry
   // chain out of the state-dependent reload/enable path at 168 MHz.
   always @(negedge rst_n or posedge clk)
     if (!rst_n) begin
        tick <= 0;
        watchdog <= 0;
        watchdog_minus <= 0;
        watchdog_expired <= 1;
     end else begin
        tick <= tick + 1'b1;
        if (renew_watchdog) begin
           watchdog <= 20'(timeout_ticks);
           watchdog_minus <= 20'(timeout_ticks - 1);
           watchdog_expired <= 0;
        end else begin
           watchdog_minus <= watchdog - 1'b1;
           watchdog_expired <= watchdog == 0;
           if (active && tick == 0 && !watchdog_expired)
             watchdog <= watchdog_minus;
        end
     end

   always @(negedge rst_n or posedge clk)
     if (!rst_n)
       error <= 0;
     else if (go && !active)
       error <= 0;
     else if (error == 0 && error_event != 0)
       error <= error_event;

   always @(negedge rst_n or posedge clk)
     if (!rst_n) begin
        state <= state_bit(IDLE);
        after_spi <= state_bit(IDLE);
        after_memory <= state_bit(IDLE);
        active <= 0;
        done <= 0;
        error_event <= 0;
        completed <= 0;
        deselect <= 0;
        spi_start <= 0;
        spi_tx <= '1;
        spi_clear <= 0;
        direction <= 0;
        cancelled <= 0;
        accepted <= 0;
        busy_seen <= 0;
        busy_action <= 0;
        busy_grace <= 0;
        pointer <= 0;
        remaining <= 0;
        remaining_minus <= 0;
        last_sector <= 0;
        command <= 0;
        command_index <= 0;
        byte_index <= 0;
        received <= 0;
        data_crc <= 0;
        cache_valid <= 0;
        cache_word <= 0;
        write_byte <= 0;
        packed_word <= 0;
        packed_mask <= 0;
        memory_valid <= 0;
        memory_address <= 0;
        memory_data <= 0;
        memory_mask <= 0;
        renew_watchdog <= 0;
        range_end_q <= 0;
        invalid_descriptor <= 0;
     end else begin
        spi_start <= 0;
        spi_clear <= 0;
        deselect <= 0;
        last_sector <= remaining == 1;
        remaining_minus <= remaining - 1'b1;
        renew_watchdog <= 0;
        error_event <= 0;
        if (active && !cancelled &&
            (!present || abort || (watchdog_expired && !renew_watchdog))) begin
           cancelled <= 1;
           if (error == 0)
             error_event <= !present ? 8'd6 : abort ? 8'd7 : 8'd5;
        end

        unique case (1'b1)
          state[IDLE]:
            if (go) begin
               active <= 1;
               done <= 0;
               completed <= 0;
               direction <= write_data;
               cancelled <= 0;
               pointer <= address;
               remaining <= count[15:0];
               command <= {write_data ? 8'h59 : 8'h52, argument};
               command_index <= 0;
               cache_valid <= 0;
               packed_mask <= 0;
               spi_clear <= 3;
               renew_watchdog <= 1;
               range_end_q <= range_end;
               invalid_descriptor <= address[31:25] != 7'h20 ||
                                     count == 0 || count[31:16] != 0;
               state <= state_bit(VALIDATE);
            end
          state[VALIDATE]:
            if (invalid_descriptor || range_end_q > 33'h2000000) begin
                  error_event <= 8;
                  state <= state_bit(FINISH);
            end else
              state <= state_bit(COMMAND);
          state[COMMAND]: transfer(command_index == 5 ? {spi_crc7, 1'b1} :
                            command[39:32], COMMAND_NEXT);
          state[COMMAND_NEXT]:
            if (command_index == 5)
              state <= state_bit(R1);
            else begin
               command <= {command[31:0], 8'hff};
               command_index <= command_index + 1'b1;
               state <= state_bit(COMMAND);
            end
          state[R1]: transfer(8'hff, R1_CHECK);
          state[R1_CHECK]:
            if (received[7])
              state <= state_bit(R1);
            else if (received != 0) begin
               error_event <= 1;
               state <= state_bit(FINISH);
            end else begin
               renew_watchdog <= 1;
               byte_index <= 0;
               data_crc <= 0;
               state <= state_bit(direction ? WRITE_GAP : READ_TOKEN);
            end
          state[READ_TOKEN]: transfer(8'hff, READ_TOKEN_CHECK);
          state[READ_TOKEN_CHECK]:
            if (received == 8'hff)
              state <= state_bit(READ_TOKEN);
            else if (received == 8'hfe) begin
               data_crc <= 0;
               byte_index <= 0;
               renew_watchdog <= 1;
               state <= state_bit(READ_BYTE);
            end else begin
               error_event <= 2;
               command_index <= 0;
               state <= state_bit(STOP_COMMAND);
            end
          state[READ_BYTE]:
            // CMD12 ends with the final CRC byte. The card cannot start
            // another block while DMA is draining the last memory write.
            transfer(last_sector && byte_index >= 508 ?
                     stop_byte(3'(byte_index - 508)) : 8'hff, READ_CHECK);
          state[READ_CHECK]: begin
             renew_watchdog <= 1;
             data_crc <= crc_byte(data_crc, received);
             if (byte_index < 512) begin
                packed_word[pointer[1:0]*8+:8] <= received;
                packed_mask[pointer[1:0]] <= 1;
                memory_address <= {pointer[24:2], 2'b0};
                pointer <= pointer + 1'b1;
                if (pointer[1:0] == 3 || byte_index == 511) begin
                   after_memory <= state_bit(READ_ADVANCE);
                   state <= state_bit(MEMORY_START);
                end else
                  state <= state_bit(READ_ADVANCE);
             end else if (byte_index == 512) begin
                byte_index <= 513;
                state <= state_bit(READ_BYTE);
             end else
               state <= state_bit(READ_END);
          end
          state[READ_END]: begin
                if (data_crc == 0)
                  completed <= completed + 1'b1;
                else
                  error_event <= 3;
                if (last_sector)
                  state <= state_bit(STOP_STUFF);
                else if (data_crc != 0) begin
                   command_index <= 0;
                   state <= state_bit(STOP_COMMAND);
                end else begin
                   remaining <= remaining_minus;
                   state <= state_bit(READ_TOKEN);
             end
          end
          state[READ_ADVANCE]: begin
             byte_index <= byte_index + 1'b1;
             state <= state_bit(READ_BYTE);
          end
          state[WRITE_GAP]: transfer(8'hff, WRITE_TOKEN);
          state[WRITE_TOKEN]: begin
             data_crc <= 0;
             byte_index <= 0;
             transfer(8'hfc, WRITE_LOAD);
          end
          state[WRITE_LOAD]:
            if (cache_valid) begin
               write_byte <= cache_word[pointer[1:0]*8+:8];
               state <= state_bit(WRITE_BYTE);
            end
            else begin
               memory_address <= {pointer[24:2], 2'b0};
               after_memory <= state_bit(WRITE_LOAD);
               state <= state_bit(MEMORY_START);
            end
          state[WRITE_BYTE]: begin
             data_crc <= crc_byte(data_crc, write_byte);
             transfer(write_byte, WRITE_ADVANCE);
          end
          state[WRITE_ADVANCE]: begin
             renew_watchdog <= 1;
             pointer <= pointer + 1'b1;
             if (pointer[1:0] == 3)
               cache_valid <= 0;
             if (byte_index == 511)
               state <= state_bit(WRITE_CRC_HI);
             else begin
                byte_index <= byte_index + 1'b1;
                state <= state_bit(WRITE_LOAD);
             end
          end
          state[WRITE_CRC_HI]: transfer(data_crc[15:8], WRITE_CRC_LO);
          state[WRITE_CRC_LO]: transfer(data_crc[7:0], WRITE_RESPONSE);
          state[WRITE_RESPONSE]: transfer(8'hff, WRITE_RESPONSE_CHECK);
          state[WRITE_RESPONSE_CHECK]:
            if (received == 8'hff)
              state <= state_bit(WRITE_RESPONSE);
            else begin
               accepted <= (received & 8'h1f) == 8'h05;
               if ((received & 8'h1f) != 8'h05)
                 error_event <= 4;
               busy_action <= 0;
               state <= state_bit(BUSY_INIT);
            end
          state[WRITE_STOP]: begin
             busy_action <= 1;
             transfer(8'hfd, BUSY_INIT);
          end
          state[STOP_COMMAND]: transfer(stop_byte(command_index), STOP_COMMAND_NEXT);
          state[STOP_COMMAND_NEXT]:
            if (command_index == 5)
              state <= state_bit(STOP_STUFF);
            else begin
               command_index <= command_index + 1'b1;
               state <= state_bit(STOP_COMMAND);
            end
          state[STOP_STUFF]: transfer(8'hff, STOP_R1);
          state[STOP_R1]: transfer(8'hff, STOP_R1_CHECK);
          state[STOP_R1_CHECK]:
            if (received[7])
              state <= state_bit(STOP_R1);
            else begin
               if (received != 0 && error == 0)
                 error_event <= 9;
               busy_action <= 1;
               state <= state_bit(BUSY_INIT);
            end
          state[BUSY_INIT]: begin
             busy_seen <= 0;
             busy_grace <= 9;
             renew_watchdog <= 1;
             state <= state_bit(BUSY_BYTE);
          end
          state[BUSY_BYTE]: transfer(8'hff, BUSY_CHECK);
          state[BUSY_CHECK]:
            if (received == 0) begin
               busy_seen <= 1;
               state <= state_bit(BUSY_BYTE);
            end else if (busy_seen || busy_grace == 1) begin
               renew_watchdog <= 1;
               if (busy_action != 0)
                 state <= state_bit(FINISH);
               else if (!accepted) begin
                  command_index <= 0;
                  state <= state_bit(STOP_COMMAND);
               end else
                 state <= state_bit(WRITE_COMPLETE);
            end else begin
               busy_grace <= busy_grace - 1'b1;
               state <= state_bit(BUSY_BYTE);
            end
          state[WRITE_COMPLETE]: begin
            completed <= completed + 1'b1;
            remaining <= remaining_minus;
            state <= state_bit(last_sector ? WRITE_STOP : WRITE_GAP);
          end
          state[MEMORY_START]: begin
             memory_data <= packed_word;
             memory_mask <= direction ? 4'b0 : packed_mask;
             memory_valid <= 1;
             state <= state_bit(MEMORY_WAIT);
          end
          state[MEMORY_WAIT]:
            if (memory_ready) begin
               cache_word <= memory_read;
               cache_valid <= direction;
               packed_mask <= 0;
               memory_valid <= 0;
               state <= state_bit(MEMORY_DROP);
            end
          state[MEMORY_DROP]: state <= cancelled ? state_bit(FINISH) : after_memory;
          state[SPI_WAIT]:
            if (spi_done) begin
               received <= spi_rx;
               state <= after_spi;
            end
          state[FINISH]: begin
             if (error_event == 0) begin
                active <= 0;
                done <= 1;
                deselect <= error != 0;
                state <= state_bit(IDLE);
             end
          end
          default: state <= state_bit(IDLE);
        endcase
        // Never withdraw an accepted memory request or truncate a byte.
        // Cancel only the next launch, rather than gating every datapath
        // register with the abort/state decoder.
        if (cancelled && !state[SPI_WAIT] && !state[MEMORY_WAIT] &&
            !state[MEMORY_DROP] && !state[FINISH] && !state[IDLE]) begin
           state <= state_bit(FINISH);
           spi_start <= 0;
           if (state[MEMORY_START])
             memory_valid <= 0;
        end
     end
endmodule
