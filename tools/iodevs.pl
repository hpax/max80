#!/usr/bin/perl
#
# Generate I/O-device boilerplate for firmware and Verilog
#

use integer;
use strict;
use File::Spec;

# Variables from configuration file
our $iodev_addr_bits;
our $iodev_addr_shift;
our @sysirqs;
our @iodevs;


sub generate_h($) {
    my($out) = @_;

    print $out "#ifndef IODEVS_H\n";
    print $out "#define IODEVS_H\n\n";

    printf $out "#define IODEV_ADDR_BITS %d\n", $iodev_addr_bits;
    printf $out "#define IODEV_ADDR_SHIFT %d\n", $iodev_addr_shift;

    my $ndev = 0;
    my $nirq = 0;

    print $out "\n";

    foreach my $sysirq (@sysirqs) {
	printf $out "#define %s_IRQ\n", uc($sysirq), $nirq++;
    }

    foreach my $dev (@iodevs) {
	my $dcount = $dev->{-count};
	my $icount = length($dev->{-irq});

	$dcount = 1 unless (defined($dcount));

	next unless ($dcount);

	my $name = uc($dev->{-name});

	printf $out "\n#define %s_DEV %d\n", $name, $ndev;
	printf $out "#define %s_DEV_COUNT %d\n", $name, $dcount;
	if ($icount) {
	    printf $out "#define %s_IRQ %d\n", $name, $nirq;
	}

	$ndev += $dcount;
	$nirq += $dcount * $icount;
    }

    printf $out "\n#define IRQ_VECTORS %d\n", $nirq;

    print $out "\n#endif /* IODEVS_H */\n";
}

sub generate_irqtbl($)
{
    my($out) = @_;

    my $nirq = 0;
    my @irqtbl = ();

    print $out "#include \"picorv32.h\"\n";
    print $out "#include \"irq.h\"\n\n";

    foreach my $sysirq (@sysirqs) {
	push(@irqtbl, [$sysirq, 1]);
	$nirq++;
    }

    foreach my $dev (@iodevs) {
	my $dcount = $dev->{-count};
	my $icount = length($dev->{-irq});

	$dcount = 1 unless (defined($dcount));

	next unless ($dcount && $icount);

	my $name = $dev->{-name};

	push(@irqtbl, [$name, $dcount*$icount]);
	$nirq += $dcount*$icount;
    }

    print $out "static void irqhandler_spurious(unsigned int vector)\n";
    print $out "{\n";
    print $out "\tmask_irq(vector);\n";
    print $out "}\n\n";

    foreach my $irq (@irqtbl) {
	printf $out "void irqhandler_%s(unsigned int) __attribute__((weak,alias(\"irqhandler_spurious\")));\n", $irq->[0];

    }
    print $out "\nirqhandler_t __attribute__((section(\".sdata\")))\n";
    printf $out "__irq_handler_table[%d] = {\n", $nirq;
    foreach my $irq (@irqtbl) {
	for (my $i = 0; $i < $irq->[1]; $i++) {
	    printf $out "\tirqhandler_%s,\n", $irq->[0];
	}
    }
    print $out "};\n\n";

}

sub generate_verilog($)
{
    my($out) = @_;

    my $ndev = 0;
    my $nirq = scalar(@sysirqs);
    my $irq_edge = 0;

    my @imux = ();
    my @wait = ();
    my @valid = ();
    my @irqs = ();

    print $out "\twire [31:0] iodev_rdata;\n";
    printf $out "\twire [%d:0] iodev_valid = iodev_mem_valid << cpu_mem_addr[%d:%d];\n",
	(1 << $iodev_addr_bits)-1,
	$iodev_addr_shift+$iodev_addr_bits-1, $iodev_addr_shift;

    print $out "\n";

    foreach my $dev (@iodevs) {
	my $dcount = $dev->{-count};
	my $irq    = $dev->{-irq};

	$dcount = 1 unless (defined($dcount));

	next unless ($dcount);

	my $name = $dev->{-name};

	my $didx = ($dcount > 1) ? sprintf('[0:%d]', $dcount-1) : '';

	printf $out "\twire [31:0] iodev_rdata_%s%s;\n", $name, $didx;
	if ($irq ne '') {
	    printf $out "\twire [%2d:0] iodev_irq_%s%s;\n",
		length($irq)-1, $name, $didx;
	}

	printf $out "\twire [%2d:0] iodev_valid_%s = iodev_valid[%d:%d];\n",
	    $dcount-1, $name, $ndev+$dcount-1, $ndev;

	printf $out "\ttri1 [%2d:0] iodev_wait_n_%s;\n", $dcount-1, $name;
	push(@wait, "(&iodev_wait_n_$name)");

	print $out "\n";

	for (my $d = 0; $d < $dcount; $d++) {
	    my $dsuf = ($dcount > 1) ? "[$d]" : '';

	    push(@imux, "iodev_rdata_$name$dsuf");
	    for (my $i = 0; $i < length($irq); $i++) {
		my $isuf = "[$i]";
		my $type = substr($irq,$i,1);

		push(@irqs, "iodev_irq_$name$dsuf$isuf");

		if ($type eq 'e') {
		    $irq_edge |= 1 << $nirq;
		}

		$nirq++;
	    }
	    $ndev++;
	}
    }

    print  $out "\t// I/O input MUX\n";
    print  $out "\talways \@(\*)\n";
    printf $out "\t\tcase (cpu_mem_addr[%d:%d])\n",
	$iodev_addr_shift+$iodev_addr_bits-1, $iodev_addr_shift;
    my $ndev = 0;
    foreach my $dev (@imux) {
	printf $out "\t\t\t%d'd%d:\t iodev_rdata = %s;\n",
	    $iodev_addr_bits, $ndev++, $dev;
    }
    print $out "\t\t\tdefault: iodev_rdata = 32'hffffffff;\n";
    print $out "\t\tendcase\n";

    print $out "\n";

    print $out "\ttri0 [31:0] sys_irq;\n";
    my $nirq = scalar(@sysirqs);
    foreach my $irq (@irqs) {
	printf $out "\tassign sys_irq[%2d] = %s;\n", $nirq++, $irq;
    }
    print $out "\n";

    printf $out "\tlocalparam [31:0] irq_edge_mask =  32'h%08x;\n", $irq_edge;
    printf $out "\tlocalparam [31:0] irq_masked    = ~32'h%08x;\n\n",
	((1 << $nirq)-1);

    printf $out "\twire iodev_wait_n = ";
    if (scalar(@wait)) {
	print $out join(" & \n\t\t", @wait);
    } else {
	print $out "1'b1";
    }
    print $out ";\n";
}

my($mode, $infile, $outfile) = @ARGV;

unless (defined(do File::Spec->rel2abs($infile))) {
    die "$0: $infile: $@\n"
}

open(my $out, '>', $outfile) or die;

if ($mode eq 'h') {
    generate_h($out);
} elsif ($mode eq 'c') {
    generate_irqtbl($out);
} elsif ($mode eq 'v') {
    generate_verilog($out);
}

close($out);
