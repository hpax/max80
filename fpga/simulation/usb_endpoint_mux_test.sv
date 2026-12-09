// Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
`timescale 1ns/1ps

module usb_endpoint_mux_test;
   import usb_endpoint_types::*;

   bit valid;
   bit [3:0] token_ep;
   usb_endpoint ep[0:2]();
   usb_endpoint ept();
   usb_ep_c_t config_ep[0:2];
   usb_ep_d_t data_ep[0:2];

   assign ept.uc = '{ ep_select:token_ep, default:'b0 };
   assign ept.u = '{ default:'b0 };
   assign ept.ux = '{ default:'b0 };

   for (genvar i = 0; i < 3; i++) begin : endpoints
      assign ep[i].c = config_ep[i];
      assign ep[i].d = data_ep[i];
   end

   usbf_endpoint_mux #(.endpoint_channels(3)) dut (
      .valid_i (valid), .ep_u (ep), .ep_d (ept)
   );

   task automatic check_endpoint(input bit enabled, input bit [3:0] number,
				 input int selected);
      valid = enabled;
      token_ep = number;
      #1;
      if (selected >= 0) begin
	 assert (ept.c === config_ep[selected])
	   else $fatal(1, "Incorrect configuration for endpoint %0d", number);
	 assert (ept.d === data_ep[selected])
	   else $fatal(1, "Configuration and data selected different endpoints");
      end else begin
	 assert (ept.c === usb_ep_c_t'{ default:'b0 } &&
		 ept.d === usb_ep_d_t'{ default:'b0 })
	   else $fatal(1, "Invalid endpoint retained configuration or data");
      end
   endtask

   initial begin
      config_ep[0] = '{ ep_num:0, ep_mask:15, ep_max_pkt:8 };
      config_ep[1] = '{ ep_num:1, ep_mask:15, ep_max_pkt:64 };
      config_ep[2] = '{ ep_num:2, ep_mask:14, ep_max_pkt:16 };
      for (int i = 0; i < 3; i++)
	data_ep[i] = '{ tx_data:8'(i + 1), default:'b0 };

      check_endpoint(1, 0, 0);
      check_endpoint(1, 1, 1);
      check_endpoint(1, 2, 2);
      check_endpoint(1, 3, 2);
      check_endpoint(1, 4, -1);
      check_endpoint(1, 0, 0);
      check_endpoint(0, 0, -1);
      config_ep[2] = '{ ep_num:0, ep_mask:0, ep_max_pkt:16 };
      check_endpoint(1, 1, 1);
      check_endpoint(1, 0, 0);
      check_endpoint(1, 4, 2);
      $display("USB endpoint configuration mux tests passed");
      $finish;
   end
endmodule
