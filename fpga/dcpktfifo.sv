// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
//
// dcpktfifo.sv
//
// Dual-clock RAM-based FIFO with transaction support (commit/abort)
//

// Parametric synchronous RAM module, dual clock,
// one read and one write port; output data not
// registered
module dcqram
#(
  parameter wbits,		// log2(size in words)
  parameter width = 8
)
   (
    input	       wclk,
    input	       wstb,
    input [wbits-1:0]  waddr,
    input [width-1:0]  wdata,

    input	       rclk,
    input [wbits-1:0]  raddr,
    output [width-1:0] rdata
    );

`ifdef ALTERA_RESERVED_QIS
   (* ramstyle = "no_rw_check" *)
`endif
   reg [width-1:0]     mem[0:(1 << wbits)-1];

   always @(posedge wclk)
     if (wstb)
       mem[waddr] <= wdata;

   reg [wbits-1:0]     raddr_q;

   assign rdata = mem[raddr_q];

   always @(posedge rclk)
     raddr_q <= raddr;
endmodule // dcqram

module dcpkt_pointer
  #(parameter width = 10)
   (
    input		  srst_n,
    input		  sclk,
    input [width-1:0]	  pointer,
    input		  drst_n,
    input		  dclk,
    output reg [width-1:0] q
    );

   reg [width-1:0] payload;
   reg		  request;
   reg		  acknowledge;
   reg		  capture;
   wire		  request_d, acknowledge_s;
   wire [width-1:0] payload_d = payload;

   synchronizer request_sync (
      .rst_n (drst_n), .clk (dclk), .d (request), .q (request_d)
   );
   synchronizer acknowledge_sync (
      .rst_n (srst_n), .clk (sclk), .d (acknowledge), .q (acknowledge_s)
   );

   // Hold one snapshot until capture is acknowledged; later commits coalesce.
   always_ff @(negedge srst_n or posedge sclk)
     if (~srst_n) begin
	payload <= 'b0;
	request <= 1'b0;
     end else if (request == acknowledge_s && payload != pointer) begin
	payload <= pointer;
	request <= ~request;
     end

   // The extra capture cycle supplies the bundled-data settling window.
   always_ff @(negedge drst_n or posedge dclk)
     if (~drst_n) begin
	q	    <= 'b0;
	acknowledge <= 1'b0;
	capture	    <= 1'b0;
     end else if (capture) begin
	q	    <= payload_d;
	acknowledge <= request_d;
	capture	    <= 1'b0;
     end else if (request_d != acknowledge) begin
	capture <= 1'b1;
     end
endmodule // dcpkt_pointer

module dcpktfifo
  #(
    parameter	    wbits     = 10,
    parameter	    width     = 8,
    parameter [0:0] wtrans    = 1'b1, // Support transactions on write side
    parameter [0:0] rtrans    = 1'b1  // Support transactions on read side
    )
   (
    input		   rst_n,

    input		   wclk,
    input		   wstb,
    input		   wcommit,
    input		   wabort,
    input [width-1:0]	   wdata,
    output reg [wbits-1:0] wnfree,
    output reg		   wempty,
    output reg		   wfull,

    input		   rclk,
    input		   rstb,
    input		   rcommit,
    input		   rabort,
    output [width-1:0]	   rdata,
    output reg [wbits-1:0] rnavail,
    output reg		   rempty,
    output reg		   rlast,
    output reg		   remptyh, // Cleared only on abort/commit
    output reg		   rlasth,  // Cleared only on abort/commit
    output reg		   rfull
    );

   wire wrst_n, rrst_n;
   synchronizer write_reset (
      .rst_n (rst_n), .clk (wclk), .d (1'b1), .q (wrst_n)
   );
   synchronizer read_reset (
      .rst_n (rst_n), .clk (rclk), .d (1'b1), .q (rrst_n)
   );

   reg [wbits-1:0]  wtaddr;	// Transient write address
   reg [wbits-1:0]  wcaddr;	// Committed write address
   wire [wbits-1:0] w_rcaddr;	// rcaddr latched in the wclk domain

   wire		    wcommit_w = wtrans ? wcommit : 1'b1;
   wire		    wabort_w  = wtrans ? wabort : 1'b0;
   wire		    wstb_w = wrst_n & wstb & ~wfull & ~wabort_w;
   wire [wbits-1:0] wtaddr_next = wabort_w ? wcaddr : wtaddr + wstb_w;
   wire [wbits-1:0] wnused = wtaddr_next - w_rcaddr;

   always_ff @(negedge wrst_n or posedge wclk)
     if (~wrst_n)
       begin
	  wtaddr   <= 'b0;
	  wcaddr   <= 'b0;
	  wnfree   <= 'b0;
	  wempty   <= 1'b1;
	  wfull    <= 1'b1; // Backpressure until the write domain leaves reset.
       end
     else
       begin
	  wtaddr <= wtaddr_next;
	  if (wcommit_w & ~wabort_w)
	    wcaddr <= wtaddr_next;

	  wnfree <= ~wnused;
	  wempty <= ~|wnused;
	  wfull  <= &wnused;
       end // else: !if(~rst_n)

   reg [wbits-1:0]  rtaddr;	// Transient read address
   reg [wbits-1:0]  rcaddr;	// Committed read address
   wire [wbits-1:0] r_wcaddr;	// wcaddr latched in the rclk domain

   wire		    rcommit_w = rtrans ? rcommit : 1'b1;
   wire		    rabort_w  = rtrans ? rabort : 1'b0;
   wire		    rstb_w = rrst_n & rstb & ~rempty &
				    ~(rabort_w & ~rcommit_w);

   wire [wbits-1:0] rtaddr_next = (rabort_w & ~rcommit_w)
		    ? rcaddr : rtaddr + rstb_w;
   wire [wbits-1:0] rnused_w    = r_wcaddr - rtaddr_next;

   always_ff @(negedge rrst_n or posedge rclk)
     if (~rrst_n)
       begin
	  rtaddr   <= 'b0;
	  rcaddr   <= 'b0;
	  rnavail  <= 'b0;
	  rempty   <= 1'b1;
	  remptyh  <= 1'b1;
	  rlast    <= 1'b1;
	  rlasth   <= 1'b1;
	  rfull    <= 1'b0;
       end
     else
       begin
	  rtaddr <= rtaddr_next;
	  if (rcommit_w)
	    rcaddr <= rtaddr_next;

	  rnavail <= rnused_w;
	  rempty  <= ~|rnused_w;
	  remptyh <= ~|rnused_w | (remptyh & ~(rcommit_w|rabort_w));
	  rlast   <= ~|rnused_w[wbits-1:1];
	  rlasth  <= ~|rnused_w[wbits-1:1] | (rlasth & ~(rcommit_w|rabort_w));
	  rfull   <= &rnused_w;
       end // else: !if(~rst_n)

   // Only committed ownership crosses domains; transient pointers stay local.

   dcpkt_pointer #(.width(wbits))
   read_pointer (
	       .srst_n (rrst_n),
	       .sclk   (rclk),
	       .pointer(rcaddr),
	       .drst_n (wrst_n),
	       .dclk   (wclk),
	       .q      (w_rcaddr)
	       );

   dcpkt_pointer #(.width(wbits))
   write_pointer (
	       .srst_n (wrst_n),
	       .sclk   (wclk),
	       .pointer(wcaddr),
	       .drst_n (rrst_n),
	       .dclk   (rclk),
	       .q      (r_wcaddr)
	       );

   //
   // Memory array
   //
   dcqram #(.wbits(wbits), .width(width))
   ram (
	.wclk  (wclk),
	.wstb  (wstb_w),
	.waddr (wtaddr),
	.wdata (wdata),

	.rclk  (rclk),
	.raddr (rtaddr_next),
	.rdata (rdata)
	);

   // For debugging
   (* preserve, noprune *) reg wflag;
   always_ff @(negedge wrst_n or posedge wclk)
     if (~wrst_n)
       wflag <= 1'b0;
     else
       wflag <= (wflag | wstb_w) & ~(wcommit_w|wabort_w);

   (* preserve, noprune *) reg rflag;
   always_ff @(negedge rrst_n or posedge rclk)
     if (~rrst_n)
       rflag <= 1'b0;
     else
       rflag <= (rflag | rstb_w) & ~(rcommit_w|rabort_w);

endmodule // dcpktfifo
