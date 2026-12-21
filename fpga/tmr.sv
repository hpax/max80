//
// tmr.sv
//
// Simple deadline timer
// Asserts, in a rollover-safe manner, irq if cpu_time > deadline.
//
// Supports up to 32 bits (2^31 / 56 MHz = 38.3 s)
//
module tmr #(
   parameter int timer_bits = 32
)
(
   input		rst_n,
   input		sys_clk,
   input [63:0]		cpu_time,
   input		cpu_valid,
   input  [3:0]		cpu_wstrb,
   input  [1:0]		cpu_addr,
   output [31:0]	cpu_rdata,
   input [31:0]		cpu_wdata,
   output		irq
);

   logic [timer_bits-1:0] deadline;
   logic		  enable;

   always_ff @(negedge rst_n or posedge sys_clk) begin
      if (~rst_n) begin
	 deadline <= 'bx;
	 enable   <= 1'b0;
      end else begin
	 if (cpu_valid & |cpu_wstrb) begin
	    unique casez (cpu_addr[0])
	      1'b0:  deadline[timer_bits-1:0]  <= cpu_wdata;
	      1'b1:  enable <= cpu_wdata[0];
	    endcase
	 end
      end
   end

   always_comb begin
      unique casez (cpu_addr[0])
	1'b0:	cpu_rdata   = deadline;
	1'b1:	cpu_rdata  = { 31'b0, enable };
	default: cpu_rdata = 32'bx;
      endcase
   end

   logic signed [timer_bits-1:0] delta;
   always_comb
     delta = cpu_time[timer_bits-1:0] - deadline;

   always_ff @(negedge rst_n or posedge sys_clk) begin
      if (~rst_n)
	 irq <= 1'b0;
      else
	 irq <= enable & ~delta[timer_bits-1];
   end
endmodule
