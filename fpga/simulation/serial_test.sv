// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module serial_test;
   bit clk, rst_n;
   bit divisor_wstrb;
   bit [31:0] divisor_wdata;
   bit [1:0] tx_break, tx_wstrb;
   bit [7:0] tx_data[0:1];
   wire [1:0] tty_tx;
   wire [31:0] divisor[0:1];
   time break_end;
   always #5 clk = ~clk;

   for (genvar i = 0; i < 2; i++) begin : ports
      serial #(
	 .ENABLE_RX_DATA(1'b0), .ENABLE_RX_BREAK(1'b0),
	 .ENABLE_TX_DATA(1'b1), .ENABLE_TX_BREAK(i != 0),
	 .BAUDRATE_SETTABLE(i != 0), .BAUDRATE(16), .TTY_CLK(256),
	 .NCO_BITS(8)
      ) dut (
	 .rst_n (rst_n), .clk (clk), .tty_tx (tty_tx[i]), .tty_rx (1'b1),
	 .tx_wstrb (tx_wstrb[i]), .tx_data (tx_data[i]),
	 .tx_break (tx_break[i]), .tx_flush (1'b0),
	 .tx_full (), .tx_empty (),
	 .rx_rstrb (1'b0), .rx_flush (1'b0), .rx_data (),
	 .rx_break (), .rx_full (), .rx_empty (),
	 .divisor_wdata (divisor_wdata), .divisor_wstrb (divisor_wstrb),
	 .divisor (divisor[i])
      );
   end

   task automatic queue_byte(input int port, input bit [7:0] data);
      @(negedge clk);
      tx_data[port] = data;
      tx_wstrb[port] = 1'b1;
      @(negedge clk);
      tx_wstrb[port] = 1'b0;
   endtask

   task automatic sample_frame(input int port, input bit [7:0] data);
      repeat (8) @(posedge clk);
      #1;
      assert (!tty_tx[port]) else $fatal(1, "Missing start bit");
      for (int i = 0; i < 8; i++) begin
	 repeat (16) @(posedge clk);
	 #1;
	 assert (tty_tx[port] === data[i])
	   else $fatal(1, "Incorrect UART data bit %0d", i);
      end
      repeat (16) @(posedge clk);
      #1;
      assert (tty_tx[port]) else $fatal(1, "Missing stop bit");
   endtask

   initial begin
      // Model the Quartus power-up value of the unreset NCO accumulators.
      force ports[0].dut.nco_q = 8'b0;
      force ports[1].dut.nco_q = 8'b0;
      repeat (2) @(negedge clk);
      release ports[0].dut.nco_q;
      release ports[1].dut.nco_q;
      rst_n = 1'b1;

      divisor_wdata = 32'h12345640;
      divisor_wstrb = 1'b1;
      @(negedge clk);
      divisor_wstrb = 1'b0;
      assert (divisor[0] == 255 && divisor[1] == 64)
	else $fatal(1, "Fixed/configurable divisor write behavior changed");
      divisor_wdata = 32'b0;
      repeat (2) @(negedge clk);
      assert (divisor[1] == 64) else $fatal(1, "Unstrobed divisor write");
      rst_n = 1'b0;
      @(negedge clk);
      assert (divisor[0] == 255 && divisor[1] == 255)
	else $fatal(1, "Reset did not restore the baud divisor");
      rst_n = 1'b1;

      tx_break[0] = 1'b1;
      queue_byte(0, 8'ha5);
      @(negedge tty_tx[0]);
      sample_frame(0, 8'ha5);

      @(negedge clk);
      tx_break[1] = 1'b1;
      repeat (64) @(negedge clk);
      assert (!tty_tx[1]) else $fatal(1, "Enabled BREAK did not assert");
      queue_byte(1, 8'h3c);
      repeat (32) @(negedge clk);
      assert (!tty_tx[1]) else $fatal(1, "Queued data interrupted BREAK");
      tx_break[1] = 1'b0;
      @(posedge tty_tx[1]);
      break_end = $time;
      @(negedge tty_tx[1]);
      assert ($time - break_end >= 160)
	else $fatal(1, "BREAK release lost the idle bit before queued data");
      sample_frame(1, 8'h3c);
      $display("Serial baud configuration and BREAK tests passed");
      $finish;
   end

   initial begin
      #20000;
      $fatal(1, "Serial test timed out");
   end
endmodule
