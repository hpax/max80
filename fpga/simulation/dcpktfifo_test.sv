// Copyright (c) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module dcpkt_pointer_test #(
   parameter integer phase = 0, rperiod = 6
)(output bit done);
   bit sclk = 1, dclk, run_d = 1, rst_n;
   bit [9:0] pointer;
   wire srst_n, drst_n;
   wire [9:0] q;
   wire [9:0] delayed_payload;
   bit [9:0] issued[$];
   bit previous_request;
   bit [9:0] previous_payload;
   realtime launch_time;
   int publications;

   always #3.5 sclk = ~sclk;
   initial begin
      #(phase);
      dclk = 1;
      forever #(rperiod / 2.0) dclk = run_d ? ~dclk : 1'b0;
   end
   synchronizer source_reset (
      .rst_n(rst_n), .clk(sclk), .d(1'b1), .q(srst_n)
   );
   synchronizer destination_reset (
      .rst_n(rst_n), .clk(dclk), .d(1'b1), .q(drst_n)
   );
   dcpkt_pointer #(.width(10)) dut (
      .srst_n(srst_n), .sclk(sclk), .pointer(pointer),
      .drst_n(drst_n), .dclk(dclk), .q(q)
   );

   for (genvar i = 0; i < 10; i++)
     assign #(i * (2.0 * rperiod - 1.2) / 9.0)
       delayed_payload[i] = dut.payload[i];
   initial force dut.payload_d = delayed_payload;

   always @(posedge sclk) begin
      #0.001;
      if (!srst_n) begin
	 previous_request = 0;
	 previous_payload = 0;
      end else if (dut.request != previous_request) begin
	 issued.push_back(dut.payload);
	 launch_time = $realtime;
	 previous_request = dut.request;
	 previous_payload = dut.payload;
	 publications++;
      end else begin
	 assert (dut.payload === previous_payload)
	   else $fatal(1, "Unacknowledged pointer payload changed");
      end
   end
   always @(posedge dclk)
     if (drst_n && dut.capture) begin
	bit [9:0] expected;
	assert (issued.size() != 0)
	  else $fatal(1, "Pointer capture without a request");
	expected = issued.pop_front();
	assert ($realtime - launch_time >= 3 * rperiod)
	  else $fatal(1, "Pointer settling window shortened");
	#0.001;
	assert (q === expected)
	  else $fatal(1, "Mixed pointer captured: %h instead of %h", q, expected);
     end

   task automatic publish(input bit [9:0] value);
      @(negedge sclk);
      pointer = value;
      wait (q == value && dut.request == dut.acknowledge_s);
   endtask

   initial begin
      repeat (4) @(negedge sclk);
      rst_n = 1;
      wait (srst_n && drst_n);
      publish(7);
      publish(8);
      publish(64);
      publish(128);
      publish(1023);
      publish(0);

      @(negedge dclk);
      run_d = 0;
      @(negedge sclk);
      pointer = 1;
      wait (dut.request != dut.acknowledge_s);
      for (int i = 2; i <= 15; i++) begin
	 @(negedge sclk);
	 pointer = i;
      end
      assert (dut.payload == 1)
	else $fatal(1, "Busy publication did not retain its snapshot");
      run_d = 1;
      wait (q == 15 && dut.request == dut.acknowledge_s);
      assert (publications == 8 && issued.size() == 0)
	else $fatal(1, "Pending pointer updates were not coalesced");
      $display("Pointer publication, bounded skew and coalescing passed");
      done = 1;
   end
endmodule

module dcpktfifo_case #(
   parameter bit wtrans = 1, rtrans = 1,
   parameter integer phase = 0, rperiod = 6
)(output bit done);
   bit wclk = 1, rclk, run_w = 1, run_r = 1, rst_n;
   bit wstb, wcommit, wabort, rstb, rcommit, rabort;
   bit [7:0] wdata;
   wire [7:0] rdata;
   wire wfull, wempty, rempty, remptyh, rlasth;
   wire [3:0] wnfree;
   bit [7:0] model_mem[16];
   int wt, wc, rt, rc, sequence_number;

   always #3.5 wclk = run_w ? ~wclk : 1'b0;
   initial begin
      #(phase);
      rclk = 1;
      forever #(rperiod / 2.0) rclk = run_r ? ~rclk : 1'b0;
   end
   dcpktfifo #(.wbits(4), .width(8), .wtrans(wtrans), .rtrans(rtrans)) dut (
      .rst_n(rst_n), .wclk(wclk), .wstb(wstb), .wcommit(wcommit),
      .wabort(wabort), .wdata(wdata), .wnfree(wnfree),
      .wempty(wempty), .wfull(wfull), .rclk(rclk), .rstb(rstb),
      .rcommit(rcommit), .rabort(rabort), .rdata(rdata),
      .rnavail(), .rempty(rempty), .rlast(), .remptyh(remptyh),
      .rlasth(rlasth), .rfull()
   );

   always @(negedge rst_n) begin
      wt = 0;
      wc = 0;
      rt = 0;
      rc = 0;
   end
   always @(posedge wclk) begin
      bit accepted, cancelled;
      logic [7:0] previous_cell;
      int address;
      address = dut.wtaddr;
      previous_cell = dut.ram.mem[address];
      cancelled = wtrans && wabort;
      accepted = dut.wrst_n && wstb && !wfull && !cancelled;
      if (dut.wrst_n) begin
	 if (cancelled)
	   wt = wc;
	 else if (accepted) begin
	    assert (wt - rc < 15)
	      else $fatal(1, "FIFO overwrote committed ownership");
	    assert (!(dut.rrst_n && !rempty &&
		      address == dut.ram.raddr_q))
	      else $fatal(1, "RAM collision while read data was valid");
	    model_mem[wt % 16] = wdata;
	    wt++;
	 end
	 if (!cancelled && (!wtrans || wcommit))
	   wc = wt;
      end
      #0.001;
      if (!accepted)
	assert (dut.ram.mem[address] === previous_cell)
	  else $fatal(1, "Rejected/reset/aborted write changed RAM");
   end
   always @(posedge rclk)
     if (dut.rrst_n) begin
	if (rtrans && rabort && !rcommit)
	  rt = rc;
	else if (rstb && !rempty) begin
	   assert (rt < wc)
	     else $fatal(1, "FIFO consumed uncommitted data");
	   assert (rdata === model_mem[rt % 16])
	     else $fatal(1, "FIFO data mismatch W%0d R%0d at %0d", wtrans, rtrans, rt);
	   rt++;
	end
	if (!rtrans || rcommit)
	  rc = rt;
     end

   task automatic put(input bit commit_now = 0);
      @(negedge wclk);
      while (wfull) @(negedge wclk);
      wstb = 1;
      wcommit = commit_now;
      wdata = 8'(sequence_number++);
      @(negedge wclk);
      wstb = 0;
      wcommit = 0;
   endtask

   task automatic get(input bit commit_now = 0, input bit abort_now = 0);
      @(negedge rclk);
      while (rempty) @(negedge rclk);
      rstb = 1;
      rcommit = commit_now;
      rabort = abort_now;
      @(negedge rclk);
      rstb = 0;
      rcommit = 0;
      rabort = 0;
   endtask

   task automatic abort_read;
      @(negedge rclk);
      rabort = 1;
      @(negedge rclk);
      rabort = 0;
   endtask

   task automatic drain(input int count);
      if (rtrans) abort_read();
      for (int i = 0; i < count; i++)
	get(i == count - 1);
      wait (rempty && wempty && !wfull);
   endtask

   initial begin
      repeat (4) @(negedge wclk);
      rst_n = 1;
      wait (!wfull);
      if (wtrans) begin
	 for (int i = 0; i < 4; i++) put();
	 repeat (12) @(negedge rclk);
	 assert (rempty) else $fatal(1, "Speculative writes became visible");
	 @(negedge wclk);
	 wabort = 1;
	 wcommit = 1;
	 wstb = 1;
	 @(negedge wclk);
	 wabort = 0;
	 wcommit = 0;
	 wstb = 0;
	 assert (wt == 0 && wc == 0 && wnfree == 15)
	   else $fatal(1, "Write abort did not roll back accounting");
      end

      for (int i = 0; i < 7; i++) put(i == 6);
      wait (!rempty);
      if (rtrans) begin
	 assert (remptyh && rlasth)
	   else $fatal(1, "Packet boundary flags were not held");
	 abort_read();
	 repeat (3) get();
	 assert (rc == 0) else $fatal(1, "Speculative reads released ownership");
	 abort_read();
      end
      drain(7);

      put();
      put(1);
      if (rtrans) abort_read();
      get(1, 1);
      get(1);
      wait (rempty && wempty && !wfull);

      for (int i = 0; i < 15; i++) put(i == 14);
      assert (wfull) else $fatal(1, "FIFO did not reserve its spare slot");
      @(negedge wclk);
      wstb = 1;
      wdata = 8'hee;
      repeat (3) @(negedge wclk);
      wstb = 0;
      if (rtrans) begin
	 abort_read();
	 repeat (15) get();
	 repeat (10) @(negedge wclk);
	 assert (wfull) else $fatal(1, "Unacknowledged reads freed the FIFO");
      end
      drain(15);

      for (int batch = 0; batch < 24; batch++) begin
	 int count;
	 count = batch % 7 + 1;
	 for (int i = 0; i < count; i++) put(i == count - 1);
	 if (rtrans && batch % 3 == 0) begin
	    abort_read();
	    get();
	    abort_read();
	 end
	 drain(count);
      end

      @(negedge rclk);
      run_r = 0;
      repeat (3) put(1);
      repeat (12) @(negedge wclk);
      run_r = 1;
      drain(3);

      @(negedge rclk);
      run_r = 0;
      put(1);
      wait (dut.write_pointer.request != dut.write_pointer.acknowledge_s);
      rst_n = 0;
      wstb = 1;
      wdata = 8'hee;
      repeat (3) @(negedge wclk);
      wstb = 0;
      rst_n = 1;
      put(1);
      assert (!dut.rrst_n)
	else $fatal(1, "Stopped read clock released reset");
      run_r = 1;
      drain(1);

      @(negedge wclk);
      run_w = 0;
      rst_n = 0;
      repeat (3) @(negedge rclk);
      rst_n = 1;
      repeat (5) @(negedge rclk);
      assert (wfull && rempty)
	else $fatal(1, "Stopped write clock leaked pre-reset ownership");
      run_w = 1;
      put(1);
      drain(1);
      assert (rt == wc && rc == wt)
	else $fatal(1, "FIFO finished with lost or duplicated data");
      $display("FIFO transactions/reset/wrap passed W%0d R%0d", wtrans, rtrans);
      done = 1;
   end
endmodule

module dcpktfifo_test #(parameter integer phase = 0, read_period = 6);
   wire [4:0] done;
   dcpkt_pointer_test #(.phase(phase), .rperiod(read_period)) publication(done[4]);
   for (genvar i = 0; i < 4; i++) begin : modes
      dcpktfifo_case #(.wtrans(i & 1), .rtrans((i >> 1) & 1),
		      .phase(phase), .rperiod(read_period)) fifo(done[i]);
   end
   initial begin
      wait (&done);
      $display("Transactional FIFO tests passed at phase %0d, read period %0d",
	       phase, read_period);
      $finish;
   end
   initial begin
      #50000;
      $fatal(1, "Transactional FIFO test timed out");
   end
endmodule
