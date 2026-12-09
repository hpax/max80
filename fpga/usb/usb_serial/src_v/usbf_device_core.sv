// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
//-----------------------------------------------------------------
//                       USB Serial Port
//                            V0.1
//                     Ultra-Embedded.com
//                       Copyright 2020
//
//                 Email: admin@ultra-embedded.com
//
//                         License: LGPL
//-----------------------------------------------------------------
//
// This source file may be used and distributed without
// restriction provided that this copyright statement is not
// removed from the file and that any derivative work contains
// the original copyright notice and the associated disclaimer.
//
// This source file is free software; you can redistribute it
// and/or modify it under the terms of the GNU Lesser General
// Public License as published by the Free Software Foundation;
// either version 2.1 of the License, or (at your option) any
// later version.
//
// This source is distributed in the hope that it will be
// useful, but WITHOUT ANY WARRANTY; without even the implied
// warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
// PURPOSE.  See the GNU Lesser General Public License for more
// details.
//
// You should have received a copy of the GNU Lesser General
// Public License along with this source; if not, write to the
// Free Software Foundation, Inc., 59 Temple Place, Suite 330,
// Boston, MA  02111-1307  USA
//-----------------------------------------------------------------

//-----------------------------------------------------------------
//                          Generated File
//-----------------------------------------------------------------

`include "../../usbparam.vh"

`define MAX_PKT_LG2	`USB_PACKET_BITS

package usb_endpoint_types;
   // Endpoint channel configuration (normally static)
   typedef struct {
      logic [3:0] ep_num;
      logic [3:0] ep_mask;
      logic [`MAX_PKT_LG2:0] ep_max_pkt;
   } usb_ep_c_t;

   // Downstream data
   typedef struct {
      logic       ep_stall;
      logic       ep_iso;
      logic       cfg_int_rx;
      logic       cfg_int_tx;
      logic       rx_space;
      logic       tx_ready;
      logic       tx_data_valid;
      logic       tx_data_strb;
      logic [7:0] tx_data;
      logic       tx_data_last;
   } usb_ep_d_t;

   // Per-endpoint upstream data
   typedef struct {
      logic	  ep_selected;
      logic       rx_valid;
      logic       tx_data_accept;
      logic	  tx_init;
      logic	  tx_ack;
      logic	  rx_init;
      logic	  rx_ack;
      logic	  rx_err;
   } usb_ep_u_t;

   // Upstream data, shared between all endpoints; included here
   // to make the interface complete. If suitable for the upstream
   // device core, however, they do not need to be multiplexed.
   typedef struct {
      logic [3:0] ep_select;	  // Currently selected endpoint
      logic [7:0] rx_data;
      logic       rx_setup;
      logic       rx_strb;
      logic       rx_last;
      logic       rx_crc_err;
   } usb_ep_uc_t;

endpackage

interface usb_endpoint;
   import usb_endpoint_types::*;

   usb_ep_c_t  c;
   usb_ep_d_t  d;
   usb_ep_u_t  u;
   usb_ep_u_t  ux;		// Unmultiplexed
   usb_ep_uc_t uc;

   // Upstream interface (toward application)
   modport ustr (
		 input  c,
		 input	d,
		 output u,
		 output ux,
		 output uc
		 );

   // Downstream interface (toward PHY)
   modport dstr (
		 output c,
		 output d,
		 input	u,
		 input  ux,
		 input	uc
		 );
endinterface // usb_endpoint

module usbf_endpoint_mux
  #(parameter endpoint_channels = 4)
   (
    input	      valid_i,
    usb_endpoint.ustr ep_u [0:endpoint_channels-1],
    usb_endpoint.dstr ep_d
    );

   import usb_endpoint_types::*;

   // Quartus seems to need these intermediate variables
   // to be able to use structures here.
   usb_ep_c_t   ep_u_c [0:endpoint_channels-1];
   usb_ep_d_t   ep_u_d [0:endpoint_channels-1];
   usb_ep_u_t   ep_d_u;
   usb_ep_uc_t  ep_d_uc;

   logic [endpoint_channels-1:-1] selected;
   assign selected[-1] = ~valid_i; // If not valid, prevents selection

   always_comb
     begin
	ep_d_u               = ep_d.u;
	ep_d_u.ep_selected   = 1'b1;
	ep_d_uc              = ep_d.uc;

	ep_d.c = '{ default:'b0 };
	ep_d.d = '{ default:'b0 };
	for (int j = 0; j < endpoint_channels; j++)
	  if (selected[j])
	    begin
	       ep_d.c = ep_u_c[j];
	       ep_d.d = ep_u_d[j];
	    end
     end

   generate
      genvar	i;
      for (i = 0; i < endpoint_channels; i++)
	begin : mux
	   always_comb
	     begin
		selected[i] = ~|selected[i-1:-1] &&
			      ((ep_d_uc.ep_select & ep_u[i].c.ep_mask) ==
			       ep_u[i].c.ep_num);

		ep_u[i].ux = ep_d_u;
		ep_u[i].uc = ep_d_uc;
		if (selected[i])
		  ep_u[i].u = ep_d_u;
		else
		  ep_u[i].u = '{ default:'b0 };

		ep_u_c[i] = ep_u[i].c;
		ep_u_d[i] = ep_u[i].d;
	     end
	end
   endgenerate
endmodule

module usbf_device_core
  #(parameter endpoint_channels = 1)
  (
   // Inputs
   input clk_i
   ,input rst_i

   ,input [ 7:0] utmi_data_i
   ,input utmi_txready_i
   ,input utmi_rxvalid_i
   ,input utmi_rxactive_i
   ,input utmi_rxerror_i
   ,input [ 1:0] utmi_linestate_i
   ,input reg_chirp_en_i
   ,input reg_int_en_sof_i
   ,input reg_sts_rst_clr_i
   ,input [ 6:0] reg_dev_addr_i

   // Outputs
   ,output intr_o
   ,output [ 7:0] utmi_data_o
   ,output utmi_txvalid_o
   ,output reg_sts_rst_o
   ,output [ 10:0] reg_sts_frame_num_o

   // Endpoint interfaces
   ,usb_endpoint.ustr ep[0:endpoint_channels-1]
   );

   genvar e;

   //-----------------------------------------------------------------
   // Defines:
   //-----------------------------------------------------------------
`include "usbf_defs.v"

`define USB_RESET_CNT_W     15

   localparam STATE_W                       = 3;
   localparam STATE_RX_IDLE                 = 3'd0;
   localparam STATE_RX_DATA                 = 3'd1;
   localparam STATE_RX_DATA_READY           = 3'd2;
   localparam STATE_RX_DATA_IGNORE          = 3'd3;
   localparam STATE_TX_DATA                 = 3'd4;
   localparam STATE_TX_DATA_COMPLETE        = 3'd5;
   localparam STATE_TX_HANDSHAKE            = 3'd6;
   localparam STATE_TX_CHIRP                = 3'd7;
   reg [STATE_W-1:0] state_q;

   //-----------------------------------------------------------------
   // Reset detection
   //-----------------------------------------------------------------
   reg [`USB_RESET_CNT_W-1:0] se0_cnt_q;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       se0_cnt_q <= `USB_RESET_CNT_W'b0;
     else if (utmi_linestate_i == 2'b0)
       begin
	  if (!se0_cnt_q[`USB_RESET_CNT_W-1])
            se0_cnt_q <= se0_cnt_q + `USB_RESET_CNT_W'd1;
       end
     else
       se0_cnt_q <= `USB_RESET_CNT_W'b0;

   wire usb_rst_w = se0_cnt_q[`USB_RESET_CNT_W-1];

   //-----------------------------------------------------------------
   // Wire / Regs
   //-----------------------------------------------------------------
`define USB_FRAME_W    11
   wire [`USB_FRAME_W-1:0] frame_num_w;

   wire                    frame_valid_w;

`define USB_DEV_W      7
   localparam usb_dev_max = (1 << `USB_DEV_W)-1;
   wire [`USB_DEV_W-1:0]   token_dev_w;

`define USB_EP_W       4
   localparam usb_ep_max = (1 << `USB_EP_W)-1;
   wire [`USB_EP_W-1:0]    token_ep_w;

`define USB_PID_W      8
   localparam usb_pid_max = (1 << `USB_PID_W)-1;
   wire [`USB_PID_W-1:0]   token_pid_w;

   wire                    token_valid_w;

   wire                    rx_data_valid_w;
   wire                    rx_data_complete_w;

   wire                    rx_handshake_w;

   reg                     tx_data_valid_r;
   reg                     tx_data_strb_r;
   reg [7:0]		   tx_data_r;
   reg			   tx_data_last_r;
   wire                    tx_data_accept_w;

   wire [7:0]		   rx_data_w;
   wire			   rx_strb_w;
   wire			   rx_last_w;
   wire			   rx_crc_err_w;

   reg			   tx_valid_q;
   reg [7:0]		   tx_pid_q;
   wire                    tx_accept_w;

   reg                     rx_space_q;
   reg                     rx_space_r;
   reg                     tx_ready_r;
   reg                     out_data_bit_r;
   reg                     in_data_bit_r;

   reg                     ep_stall_r;
   reg                     ep_iso_r;

   reg                     rx_enable_q;
   reg                     rx_setup_q;

   // Note: these registers are forced to zero for invalid endpoints
   reg [usb_ep_max:0]	   out_data_bit_q;
   reg [usb_ep_max:0]	   in_data_bit_q;

   reg [`USB_DEV_W-1:0]    current_addr_q;

   //-----------------------------------------------------------------
   // Endpoint MUX
   //-----------------------------------------------------------------
   usb_endpoint ept ();		// Endpoint selected by token

   // These members are unused on the internal, multiplexed interface.
   assign ept.ux = '{ default:'b0 };
   assign ept.u.ep_selected = 1'b0;

   assign ept.uc.ep_select = token_ep_w;
   assign ept.u.rx_init    = token_valid_w & (token_pid_w == `PID_OUT);
   assign ept.u.tx_init    = token_valid_w & (token_pid_w == `PID_IN ||
					      token_pid_w == `PID_PING);

   usbf_endpoint_mux #(.endpoint_channels(endpoint_channels))
   u_endpoint_mux
     (
      .valid_i     ( ~rst_i & ~usb_rst_w ),
      .ep_u        ( ep ),
      .ep_d        ( ept.dstr )
      );

   assign ep_stall_r = ept.d.ep_stall;
   assign ep_iso_r   = ept.d.ep_iso;

//-----------------------------------------------------------------
// SIE - TX
//-----------------------------------------------------------------
   usbf_sie_tx
     u_sie_tx
       (
	.clk_i(clk_i),
	.rst_i(rst_i),

	.enable_i(~usb_rst_w),
	.chirp_i(reg_chirp_en_i),

	// UTMI Interface
	.utmi_data_o(utmi_data_o),
	.utmi_txvalid_o(utmi_txvalid_o),
	.utmi_txready_i(utmi_txready_i),

	// Request
	.tx_valid_i(tx_valid_q),
	.tx_pid_i(tx_pid_q),
	.tx_accept_o(tx_accept_w),

	// Data
	.data_valid_i(tx_data_valid_r),
	.data_strb_i(tx_data_strb_r),
	.data_i(tx_data_r),
	.data_last_i(tx_data_last_r),
	.data_accept_o(tx_data_accept_w)
	);

   assign tx_ready_r           = ept.d.tx_ready;
   assign tx_data_valid_r      = ept.d.tx_data_valid;
   assign tx_data_strb_r       = ept.d.tx_data_strb;
   assign tx_data_r            = ept.d.tx_data;

   assign ept.u.tx_data_accept = tx_data_accept_w;

   // Always terminate a packet upon reaching the max size
   reg [`MAX_PKT_LG2-1:0]   tx_max_pkt_ctr;

   always @(posedge clk_i)
     if (token_valid_w)
       tx_max_pkt_ctr <= ept.c.ep_max_pkt - 1'b1;
     else if (tx_data_accept_w)
       tx_max_pkt_ctr <= tx_max_pkt_ctr - 1'b1;

   assign tx_data_last_r = ept.d.tx_data_last || !tx_max_pkt_ctr;

   //-----------------------------------------------------------------
   // SIE - RX
   //-----------------------------------------------------------------
   usbf_sie_rx
     u_sie_rx
       (
	.clk_i(clk_i),
	.rst_i(rst_i),

	.enable_i(~usb_rst_w && ~reg_chirp_en_i),

	// UTMI Interface
	.utmi_data_i(utmi_data_i),
	.utmi_rxvalid_i(utmi_rxvalid_i),
	.utmi_rxactive_i(utmi_rxactive_i),

	.current_addr_i(current_addr_q),

	.pid_o(token_pid_w),

	.frame_valid_o(frame_valid_w),
	.frame_number_o(reg_sts_frame_num_o),

	.token_valid_o(token_valid_w),
	.token_addr_o(token_dev_w),
	.token_ep_o(token_ep_w),
	.token_crc_err_o(),

	.handshake_valid_o(rx_handshake_w),

	.data_valid_o(rx_data_valid_w),
	.data_strb_o(rx_strb_w),
	.data_o(rx_data_w),
	.data_last_o(rx_last_w),

	.data_complete_o(rx_data_complete_w),
	.data_crc_err_o(rx_crc_err_w)
	);

   assign rx_space_r = ept.d.rx_space;

   always @(posedge clk_i or posedge rst_i)
     if (rst_i)
       rx_space_q <= 1'b0;
     else if (state_q == STATE_RX_IDLE)
       rx_space_q <= rx_space_r;

   assign ept.u.rx_valid    = rx_enable_q & rx_data_valid_w;

   assign ept.uc.rx_setup   = rx_setup_q & (token_ep_w == 4'd0);
   assign ept.uc.rx_data    = rx_data_w;
   assign ept.uc.rx_strb    = rx_strb_w;
   assign ept.uc.rx_last    = rx_last_w;
   assign ept.uc.rx_crc_err = rx_crc_err_w;
   assign ept.u.rx_err      = rx_crc_err_w;

   //-----------------------------------------------------------------
   // Next state
   //-----------------------------------------------------------------
   reg [STATE_W-1:0] next_state_r;

   always @ *
     begin
	next_state_r = state_q;

	//-----------------------------------------
	// State Machine
	//-----------------------------------------
	case (state_q)

	  //-----------------------------------------
	  // IDLE
	  //-----------------------------------------
	  STATE_RX_IDLE :
	    begin
               // Token received (OUT, IN, SETUP, PING)
               if (token_valid_w)
		 begin
		    //-------------------------------
		    // IN transfer (device -> host)
		    //-------------------------------
		    if (token_pid_w == `PID_IN)
		      begin
			 // Stalled endpoint?
			 if (ep_stall_r)
			   next_state_r  = STATE_TX_HANDSHAKE;
			 // Some data to TX?
			 else if (tx_ready_r)
			   next_state_r  = STATE_TX_DATA;
			 // No data to TX
			 else
			   next_state_r  = STATE_TX_HANDSHAKE;
		      end
		    //-------------------------------
		    // PING transfer (device -> host)
		    //-------------------------------
		    else if (token_pid_w == `PID_PING)
		      begin
			 next_state_r  = STATE_TX_HANDSHAKE;
		      end
		    //-------------------------------
		    // OUT transfer (host -> device)
		    //-------------------------------
		    else if (token_pid_w == `PID_OUT)
		      begin
			 // Stalled endpoint?
			 if (ep_stall_r)
			   next_state_r  = STATE_RX_DATA_IGNORE;
			 // Some space to rx
			 else if (rx_space_r)
			   next_state_r  = STATE_RX_DATA;
			 // No rx space, ignore receive
			 else
			   next_state_r  = STATE_RX_DATA_IGNORE;
		      end
		    //-------------------------------
		    // SETUP transfer (host -> device)
		    //-------------------------------
		    else if (token_pid_w == `PID_SETUP)
		      begin
			 // Some space to rx
			 if (rx_space_r)
			   next_state_r  = STATE_RX_DATA;
			 // No rx space, ignore receive
			 else
			   next_state_r  = STATE_RX_DATA_IGNORE;
		      end
		 end
               else if (reg_chirp_en_i)
		 next_state_r  = STATE_TX_CHIRP;
	    end

	  //-----------------------------------------
	  // RX_DATA
	  //-----------------------------------------
	  STATE_RX_DATA :
	    begin
               // TODO: Exit data state handling?

               // TODO: Sort out ISO data bit handling
               // Check for expected DATAx PID
               if ((token_pid_w == `PID_DATA0 &&  out_data_bit_r && !ep_iso_r) ||
		   (token_pid_w == `PID_DATA1 && !out_data_bit_r && !ep_iso_r))
		 next_state_r  = STATE_RX_DATA_IGNORE;
               // Receive complete
               else if (rx_data_valid_w && rx_last_w)
		 next_state_r  = STATE_RX_DATA_READY;
	    end
	  //-----------------------------------------
	  // RX_DATA_IGNORE
	  //-----------------------------------------
	  STATE_RX_DATA_IGNORE :
	    begin
               // Receive complete
               if (rx_data_valid_w && rx_last_w)
		 next_state_r  = STATE_RX_DATA_READY;
	    end
	  //-----------------------------------------
	  // RX_DATA_READY
	  //-----------------------------------------
	  STATE_RX_DATA_READY :
	    begin
               if (rx_data_complete_w)
		 begin
		    // No response on CRC16 error
		    if (rx_crc_err_w)
                      next_state_r  = STATE_RX_IDLE;
		    // ISO endpoint, no response?
		    else if (ep_iso_r)
                      next_state_r  = STATE_RX_IDLE;
		    else
                      next_state_r  = STATE_TX_HANDSHAKE;
		 end
	    end
	  //-----------------------------------------
	  // TX_DATA
	  //-----------------------------------------
	  STATE_TX_DATA :
	    begin
               if (!tx_valid_q || tx_accept_w)
		 if (tx_data_valid_r && tx_data_last_r && tx_data_accept_w)
                   next_state_r  = STATE_TX_DATA_COMPLETE;
	    end
	  //-----------------------------------------
	  // TX_HANDSHAKE
	  //-----------------------------------------
	  STATE_TX_DATA_COMPLETE :
	    begin
               next_state_r  = STATE_RX_IDLE;
	    end
	  //-----------------------------------------
	  // TX_HANDSHAKE
	  //-----------------------------------------
	  STATE_TX_HANDSHAKE :
	    begin
               if (tx_accept_w)
		 next_state_r  = STATE_RX_IDLE;
	    end
	  //-----------------------------------------
	  // TX_CHIRP
	  //-----------------------------------------
	  STATE_TX_CHIRP :
	    begin
               if (!reg_chirp_en_i)
		 next_state_r  = STATE_RX_IDLE;
	    end

	  default :
	    ;

	endcase

	//-----------------------------------------
	// USB Bus Reset (HOST->DEVICE)
	//-----------------------------------------
	if (usb_rst_w && !reg_chirp_en_i)
          next_state_r  = STATE_RX_IDLE;
     end

   // Update state
   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       state_q   <= STATE_RX_IDLE;
     else
       state_q   <= next_state_r;

   //-----------------------------------------------------------------
   // Response
   //-----------------------------------------------------------------
   reg         tx_valid_r;
   reg [7:0]   tx_pid_r;

   always @ *
     begin
	tx_valid_r = 1'b0;
	tx_pid_r   = 8'b0;

	case (state_q)
	  //-----------------------------------------
	  // IDLE
	  //-----------------------------------------
	  STATE_RX_IDLE :
	    begin
               // Token received (OUT, IN, SETUP, PING)
               if (token_valid_w)
		 begin
		    //-------------------------------
		    // IN transfer (device -> host)
		    //-------------------------------
		    if (token_pid_w == `PID_IN)
		      begin
			 // Stalled endpoint?
			 if (ep_stall_r)
			   begin
			      tx_valid_r = 1'b1;
			      tx_pid_r   = `PID_STALL;
			   end
			 // Some data to TX?
			 else if (tx_ready_r)
			   begin
			      tx_valid_r = 1'b1;
			      // TODO: Handle MDATA for ISOs
			      tx_pid_r   = in_data_bit_r ? `PID_DATA1 : `PID_DATA0;
			   end
			 // No data to TX
			 else
			   begin
			      tx_valid_r = 1'b1;
			      tx_pid_r   = `PID_NAK;
			   end
		      end
		    //-------------------------------
		    // PING transfer (device -> host)
		    //-------------------------------
		    else if (token_pid_w == `PID_PING)
		      begin
			 // Stalled endpoint?
			 if (ep_stall_r)
			   begin
			      tx_valid_r = 1'b1;
			      tx_pid_r   = `PID_STALL;
			   end
			 // Data ready to RX
			 else if (rx_space_r)
			   begin
			      tx_valid_r = 1'b1;
			      tx_pid_r   = `PID_ACK;
			   end
			 // No data to TX
			 else
			   begin
			      tx_valid_r = 1'b1;
			      tx_pid_r   = `PID_NAK;
			   end
		      end
		 end
	    end

	  //-----------------------------------------
	  // RX_DATA_READY
	  //-----------------------------------------
	  STATE_RX_DATA_READY :
	    begin
	       // Receive complete
	       if (rx_data_complete_w)
		 begin
		    // No response on CRC16 error
		    if (rx_crc_err_w)
                      ;
		    // ISO endpoint, no response?
		    else if (ep_iso_r)
                      ;
		    // Send STALL?
		    else if (ep_stall_r)
		      begin
			 tx_valid_r = 1'b1;
			 tx_pid_r   = `PID_STALL;
		      end
		    // DATAx bit mismatch
		    else if ( (token_pid_w == `PID_DATA0 && out_data_bit_r) ||
			      (token_pid_w == `PID_DATA1 && !out_data_bit_r) )
		      begin
			 // Ack transfer to resync
			 tx_valid_r = 1'b1;
			 tx_pid_r   = `PID_ACK;
		      end
		    // Send NAK
		    else if (!rx_space_q)
		      begin
			 tx_valid_r = 1'b1;
			 tx_pid_r   = `PID_NAK;
		      end
		    // TODO: USB 2.0, no more buffer space, return NYET
		    else
		      begin
			 tx_valid_r = 1'b1;
			 tx_pid_r   = `PID_ACK;
		      end
		 end
	    end

	  //-----------------------------------------
	  // TX_CHIRP
	  //-----------------------------------------
	  STATE_TX_CHIRP :
	    begin
               tx_valid_r = 1'b1;
               tx_pid_r   = 8'b0;
	    end

	  default :
	    ;

	endcase
     end

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       tx_valid_q <= 1'b0;
     else if (!tx_valid_q || tx_accept_w)
       tx_valid_q <= tx_valid_r;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       tx_pid_q <= 8'b0;
     else if (!tx_valid_q || tx_accept_w)
       tx_pid_q <= tx_pid_r;

   //-----------------------------------------------------------------
   // Receive enable
   //-----------------------------------------------------------------
   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       rx_enable_q <= 1'b0;
     else if (usb_rst_w ||reg_chirp_en_i)
       rx_enable_q <= 1'b0;
     else
       rx_enable_q <= (state_q == STATE_RX_DATA);

   //-----------------------------------------------------------------
   // Receive SETUP: Pulse on SETUP packet receive
   //-----------------------------------------------------------------
   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       rx_setup_q <= 1'b0;
     else if (usb_rst_w ||reg_chirp_en_i)
       rx_setup_q <= 1'b0;
     else if ((state_q == STATE_RX_IDLE) && token_valid_w && (token_pid_w == `PID_SETUP) && (token_ep_w == 4'd0))
       rx_setup_q <= 1'b1;
     else
       rx_setup_q <= 1'b0;

   //-----------------------------------------------------------------
   // Set Address
   //-----------------------------------------------------------------
   reg addr_update_pending_q;

   wire ep0_tx_zlp_w = ep[0].d.tx_data_valid & ~ep[0].d.tx_data_strb &
	ep[0].d.tx_data_last & ep[0].u.tx_data_accept;

   reg	sent_status_zlp_q;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       sent_status_zlp_q   <= 1'b0;
     else if (usb_rst_w)
       sent_status_zlp_q   <= 1'b0;
     else if (ep0_tx_zlp_w)
       sent_status_zlp_q   <= 1'b1;
     else if (rx_handshake_w)
       sent_status_zlp_q   <= 1'b0;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       addr_update_pending_q   <= 1'b0;
     else if ((sent_status_zlp_q && addr_update_pending_q && rx_handshake_w && token_pid_w == `PID_ACK) || usb_rst_w)
       addr_update_pending_q   <= 1'b0;
   // TODO: Use write strobe
     else if (reg_dev_addr_i != current_addr_q)
       addr_update_pending_q   <= 1'b1;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       current_addr_q  <= 'b0;
     else if (usb_rst_w)
       current_addr_q  <= 'b0;
     else if (sent_status_zlp_q && addr_update_pending_q && rx_handshake_w && token_pid_w == `PID_ACK)
       current_addr_q  <= reg_dev_addr_i;

   //-----------------------------------------------------------------
   // Endpoint data bit toggle/ACK transmit
   //-----------------------------------------------------------------
   reg	rx_ack_r;
   reg	tx_ack_r;
   reg	setup_r;

   always @ *
     begin
	rx_ack_r = 1'b0;
	tx_ack_r = 1'b0;
	setup_r  = 1'b0;

	case (state_q)
	  //-----------------------------------------
	  // RX_DATA_READY
	  //-----------------------------------------
	  STATE_RX_DATA_READY :
	    begin
	       // Receive complete
	       if (rx_data_complete_w)
		 begin
		    // No toggle on CRC16 error
		    if (rx_crc_err_w)
		      ;
		    // ISO endpoint, no response?
		    else if (ep_iso_r)
                      ; // TODO: HS handling
		    // STALL?
		    else if (ep_stall_r)
                      ;
		    // DATAx bit mismatch
		    else if ( (token_pid_w == `PID_DATA0 && out_data_bit_r) ||
			      (token_pid_w == `PID_DATA1 && !out_data_bit_r) )
                      ;
		    // NAKd
		    else if (!rx_space_q)
                      ;
		    // Data accepted - toggle data bit
		    else
		      rx_ack_r = 1'b1;
		 end
	    end
	  //-----------------------------------------
	  // RX_IDLE
	  //-----------------------------------------
	  STATE_RX_IDLE :
	    begin
               // Token received (OUT, IN, SETUP, PING)
               if (token_valid_w)
		 begin
		    // SETUP packets always start with DATA0
		    if (token_pid_w == `PID_SETUP)
		      setup_r = 1'b1;
		 end
               // ACK received
               else if (rx_handshake_w && token_pid_w == `PID_ACK)
		 tx_ack_r = 1'b1;
	    end
	  default:
            ;
	endcase
     end

   always @(posedge clk_i or posedge rst_i)
     if (rst_i)
       begin
	  out_data_bit_q <= 'b0;
	  in_data_bit_q  <= 'b0;
       end
     else
       if (usb_rst_w)
	 begin
	    out_data_bit_q <= 'b0;
	    in_data_bit_q  <= 'b0;
	 end
       else if (setup_r)
	 begin
	    out_data_bit_q[token_ep_w] <= 1'b0;
	    in_data_bit_q [token_ep_w] <= 1'b1;
	 end
       else
	 begin
	    out_data_bit_q[token_ep_w] <= out_data_bit_r ^ rx_ack_r;
	    in_data_bit_q [token_ep_w] <= in_data_bit_r  ^ tx_ack_r;
	 end // else: !if(rst_i)

   assign out_data_bit_r = out_data_bit_q[token_ep_w];
   assign in_data_bit_r  = in_data_bit_q [token_ep_w];

   assign ept.u.tx_ack  = tx_ack_r;
   assign ept.u.rx_ack  = rx_ack_r;

   //-----------------------------------------------------------------
   // Reset event
   //-----------------------------------------------------------------
   reg rst_event_q;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       rst_event_q <= 1'b0;
     else if (usb_rst_w)
       rst_event_q <= 1'b1;
     else if (reg_sts_rst_clr_i)
       rst_event_q <= 1'b0;

   assign reg_sts_rst_o = rst_event_q;

   //-----------------------------------------------------------------
   // Interrupts
   //-----------------------------------------------------------------
   reg intr_q;

   wire cfg_int_rx_r = ept.d.cfg_int_rx;
   wire cfg_int_tx_r = ept.d.cfg_int_tx;

   always @ (posedge clk_i or posedge rst_i)
     if (rst_i)
       intr_q <= 1'b0;
   // SOF
     else if (frame_valid_w && reg_int_en_sof_i)
       intr_q <= 1'b1;
   // Reset event
     else if (!rst_event_q && usb_rst_w)
       intr_q <= 1'b1;
   // Rx ready
     else if (state_q == STATE_RX_DATA_READY && rx_space_q && cfg_int_rx_r)
       intr_q <= 1'b1;
   // Tx complete
     else if (state_q == STATE_TX_DATA_COMPLETE && cfg_int_tx_r)
       intr_q <= 1'b1;
     else
       intr_q <= 1'b0;

   assign intr_o = intr_q;

   //-------------------------------------------------------------------
   // Debug
   //-------------------------------------------------------------------
`ifdef verilator
   /* verilator lint_off WIDTH */
   reg [79:0] dbg_state;

   always @ *
     begin
	dbg_state = "-";

	case (state_q)
	  STATE_RX_IDLE: dbg_state = "IDLE";
	  STATE_RX_DATA: dbg_state = "RX_DATA";
	  STATE_RX_DATA_READY: dbg_state = "RX_DATA_READY";
	  STATE_RX_DATA_IGNORE: dbg_state = "RX_IGNORE";
	  STATE_TX_DATA: dbg_state = "TX_DATA";
	  STATE_TX_DATA_COMPLETE: dbg_state = "TX_DATA_COMPLETE";
	  STATE_TX_HANDSHAKE: dbg_state = "TX_HANDSHAKE";
	  STATE_TX_CHIRP: dbg_state = "CHIRP";
	endcase
     end

   reg [79:0] dbg_pid;
   reg [7:0]  dbg_pid_r;
   always @ *
     begin
	dbg_pid = "-";

	if (tx_valid_q && tx_accept_w)
          dbg_pid_r = tx_pid_q;
	else if (token_valid_w || rx_handshake_w || rx_data_valid_w)
          dbg_pid_r = token_pid_w;
	else
          dbg_pid_r = 8'b0;

	case (dbg_pid_r)
	  // Token
	  `PID_OUT:
            dbg_pid = "OUT";
	  `PID_IN:
            dbg_pid = "IN";
	  `PID_SOF:
            dbg_pid = "SOF";
	  `PID_SETUP:
            dbg_pid = "SETUP";
	  `PID_PING:
            dbg_pid = "PING";
	  // Data
	  `PID_DATA0:
            dbg_pid = "DATA0";
	  `PID_DATA1:
            dbg_pid = "DATA1";
	  `PID_DATA2:
            dbg_pid = "DATA2";
	  `PID_MDATA:
            dbg_pid = "MDATA";
	  // Handshake
	  `PID_ACK:
            dbg_pid = "ACK";
	  `PID_NAK:
            dbg_pid = "NAK";
	  `PID_STALL:
            dbg_pid = "STALL";
	  `PID_NYET:
            dbg_pid = "NYET";
	  // Special
	  `PID_PRE:
            dbg_pid = "PRE/ERR";
	  `PID_SPLIT:
            dbg_pid = "SPLIT";
	  default:
            ;
	endcase
     end
   /* verilator lint_on WIDTH */
`endif


endmodule
