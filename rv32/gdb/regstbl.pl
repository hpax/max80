#!/usr/bin/perl
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

use strict;
use integer;
use File::Spec;

# Snake case
sub scname($) {
    my($s) = @_;
    $s =~ s/[^\w_]+/_/g;
    return $s;
}
sub usname($) {
    my($s) = @_;
    return uc(scname($s));
}
sub lsname($) {
    my($s) = @_;
    return lc(scname($s));
}
# Camel case
sub ccname($) {
    my($s) = @_;
    $s = lc($s);
    $s =~ s/[^\w_]+(\w?)/\U$1/g;
    return $s;
}

sub has_flag($$) {
    my($flag, $reg) = @_;
    return scalar grep { $_ eq $flag } @{$reg->[3]};
}

my($cfile, $hfile, $xmlfile) = @ARGV;

my @xregs = qw(zero ra sp gp tp t0 t1 t2 s0 s1 a0 a1 a2 a3 a4 a5
	       a6 a7 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 t3 t4 t5 t6);
my @xtype = (qw(na ra sp na na na na na fp na),
	     qw(arg) x 8,
	     qw(na) x 14);

my %rwcsrs = (mstatus      => 0x300,
	      mie          => 0x304,
	      mtvec        => 0x305,
	      mscratch     => 0x340,
	      mepc         => 0x341,
	      mcause       => 0x342,
	      mip          => 0x344,
	      user_context => 0x7f0,
	      cie          => 0x7f2,
	      dpc	   => 0x7b1,
	      # sys_context is technically a readonly CSR, but here
	      # it is really used to refer to dcsr.context.
	      sys_context  => 0xff4);
my %rocsrs = (misa         => 0x301,
	      ncontexts    => 0xff5,
	      mvendorid    => 0xf11,
	      marchid      => 0xf12,
	      mimpid       => 0xf13,
	      mhartid      => 0xf14,
	      # This is readonly because they belong to the debugger,
	      # but including them here allows for them to at least
	      # be examined.
	      dcsr	   => 0x7b0);
my %timers = (cycle        => 0xc00,
	      time         => 0xc01,
	      instret      => 0xc02);

my $dwarf_xbase   = 0;
my $dwarf_pc      = 64;
my $dwarf_uxbase  = 3584;
my $dwarf_timers  = 3840;
my $dwarf_csrbase = 4096;

my @regs;

# --- Shadowed registers ---

for (my $i = 0; $i < scalar(@xregs); $i++) {
    my $fl = $i ? ['xreg'] : ['xreg','ro'];
    push(@regs, [$i, 'general', $xtype[$i], $fl, $xregs[$i]]);
    push(@regs, [$i + $dwarf_uxbase, 'user', $xtype[$i], $fl, 'u'.$xregs[$i]]);
}

push(@regs, [$dwarf_pc, 'general', 'pc', [], 'pc']);
push(@regs, [$dwarf_pc + $dwarf_uxbase, 'user', 'pc', [], 'upc']);

my $shadowed_count = scalar(@regs) >> 1;

# --- CSRs ---

foreach my $csr (keys %rwcsrs) {
    push(@regs, [$dwarf_csrbase + $rwcsrs{$csr}, 'csr', 'na', [], $csr]);
}
foreach my $csr (keys %rocsrs) {
    push(@regs, [$dwarf_csrbase + $rocsrs{$csr}, 'csr', 'na', ['ro'], $csr]);
}
foreach my $csr (keys %timers) {
    push(@regs, [$dwarf_timers + $timers{$csr} - 0xc00,
		 'csr', 'timer', ['ro','64'], $csr]);
}

@regs = sort { $a->[0] <=> $b->[0] } @regs;

# --- build gdb/lldb register description XML ---

sub xml_output_feature($@) {
    my($feature,@regs) = @_;

    my $xml = "<feature name=\"$feature\">\n";
    foreach my $reg (@regs) {
	my($num, $type, $xtype, $flags, $name) = @$reg;
	$xml .= sprintf "<reg name=\"%s\"", $name;
	$xml .= sprintf " regnum=\"%d\"", $num;
	my $format = ' encoding="uint" format="hex"';
	if ($name =~ /^u?[sgt]p$/) {
	    $xml .= " type=\"data_ptr\" ";
	} elsif ($name =~ /^(u?ra|u?pc|mepc|dpc)$/) {
	    $xml .= " type=\"code_ptr\"";
	} elsif (has_flag('xreg',$reg) || $xtype eq 'timer' ||
		 $name =~ /^((user|sys)_context|ncontexts|mcause)$/) {
	    $format = '';
	}
	$xml .= $format;
	$xml .= sprintf " bitsize=\"%d\"",  has_flag('64',$reg) ? 64 : 32;
	$xml .= sprintf " group=\"%s\"", $type;
	$xml .= " save-restore=\"no\"" if (has_flag('ro',$reg));
	if (has_flag('xreg',$reg)) {
	    $xml .= sprintf " altname=\"%s%d\"",
		$type eq 'user' ? 'ux' : 'x', $num & 31;
	}
	if ($type eq 'general' && $xtype ne 'na') {
	    $name =~ /([0-9]+)$/;
	    $xtype .= $1 + 1 if ($xtype eq 'arg');
	    $xml .= sprintf " generic=\"%s\"", $xtype;
	}
	$xml .= sprintf " dwarf_regnum=\"%d\"", $num;
	$xml .= sprintf " ehframe_regnum=\"%d\"", $num;
	$xml .= "/>\n";
    }
    $xml .= "</feature>\n";
    return $xml;
}

my $xml = "<?xml version=\"1.0\"?>\n";
$xml .= "<!DOCTYPE target SYSTEM \"gdb-target.dtd\">\n";
$xml .= "<target>\n";
$xml .= "<architecture>riscv:rv32</architecture>\n";
$xml .= xml_output_feature('org.gnu.gdb.riscv.cpu',
			   grep { $_->[1] eq 'general' } @regs);
$xml .= xml_output_feature('com.zytor.myriscv.user',
			   grep { $_->[1] eq 'user' } @regs);
$xml .= xml_output_feature('org.gnu.gdb.riscv.csr',
			   grep { $_->[1] eq 'csr' } @regs);
$xml .= "</target>\n";

# Print plain XML
open(my $x, '>', $xmlfile) or die "$0: $xmlfile: $!\n";
print $x $xml;
close($x);

open(my $c, '>', $cfile) or die "$0: $cfile: $!\n";

print $c "#include \"gdbstub.h\"\n\n";
printf $c "const struct gdbstub_regs gdbstub_regs[%d] = {\n", scalar(@regs);

my $offset = 0;
foreach my $reg (@regs) {
    my $fl = '0';
    if (defined($reg->[3]) && scalar(@{$reg->[3]})) {
	$fl = join('|', map { 'RF_'.uc($_) } @{$reg->[3]});
    }
    printf $c "\t{ %4d, %5d, RC_%s, RS_%s, %s, \"%s\" },\n",
	$reg->[0], $offset, uc($reg->[1]), uc($reg->[2]), $fl, $reg->[4];
    $offset += ($fl =~ /64(\|.*)?$/) ? 8 : 4;
}
print $c "};\n\n";

# C-quote XML
$xml =~ s/\n//g;
my $cxml = $xml;
$cxml =~ s/(["\\])/\\$1/g;
$cxml =~ s/></>"\n\t"</g;

printf $c "const char gdbstub_xmlreg[%d] =\n", length($xml)+1;
print $c "\t\"", $cxml, "\";\n";
close($c);

open(my $h, '>', $hfile) or die "$0: $hfile: $!\n";
my $hdrtag = usname(File::Spec->splitpath($hfile));
print  $h "#ifndef $hdrtag\n";
print  $h "#define $hdrtag 1\n\n";
print  $h "#include \"gdbstub.h\"\n\n";
printf $h "extern const struct gdbstub_regs gdbstub_regs[%d];\n", scalar(@regs);
printf $h "extern const char gdbstub_xmlreg[%d];\n", length($xml)+1;
print  $h "\n";
printf $h "#define GDBSTUB_NREGS      %d\n", scalar(@regs);
printf $h "#define GDBSTUB_REGSIZE    %d\n", $offset;
printf $h "#define GDBSTUB_SHADOWREGS %d\n", $shadowed_count;
printf $h "#define GDBSTUB_XMLSIZE    %d\n", length($xml);

# Indexed by DWARF register number
printf $h "\nenum gdbstub_regnr {\n";
foreach my $reg (@regs) {
    printf $h "\tREG_%-19s = %4d,\n", uc($reg->[4]), $reg->[0];
}
print  $h "};\n";

# Indexed by position in the register array
printf $h "\nenum gdbstub_regidx {\n";
foreach my $reg (@regs) {
    printf $h "\tRIX_%s,\n", uc($reg->[4]);
}
print  $h "};\n";

print  $h "\n#endif /* $hdrtag */\n";
close($h);
