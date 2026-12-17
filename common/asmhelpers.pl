#!/usr/bin/perl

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

my($outfile) = @ARGV;
open(my $out, '>', $outfile) or die "$0: $outfile: $!\n";

my $guard = usname(File::Spec->splitpath($outfile));

print $out "#ifndef $guard\n#define $guard 1\n\n";

my $b;

# --- macros to convert from bitmasks to bits ---

# The & 1 provide C/gas compatibility (different sense of logical operators)

print $out "#define CTZ(x) ( \\\n";
$b = 1;
for (my $i = 0; $i < 64; $i++) {
    printf $out "\t%s ((((x) & 0x%016x) == 0) & 1) \\\n",
	$i ? '+' : ' ', $b;
    $b = ($b << 1) | $b;
}
print $out ")\n\n";

for (my $bz = 8; $bz <= 64; $bz <<= 1) {
    printf $out "#define CTZ%d(x) CTZ((x) & 0x%x)\n\n",
	$bz, (2 << ($bz-1))-1;

    print $out "#define CLZ$bz(x) ( \\\n";
    $b = 1 << ($bz-1);
    for (my $i = 0; $i < $bz; $i++) {
	printf $out "\t%s ((((x) & 0x%x) == 0) & 1) \\\n",
	    $i ? '+' : ' ', $b;
	$b = ($b >> 1) | $b;
    }
    print $out ")\n\n";
}

# --- CFI macros for "kernel" (machine context) entry ---

my $uregbase = 3584;		# LLVM calls this Fx_Q2
my $pcreg    = 64;

my @xregs = qw(zero ra sp gp tp t0 t1 t2 s0 s1 a0 a1 a2 a3 a4 a5
	       a6 a7 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 t3 t4 t5 t6);

for (my $i = 0; $i < 32; $i++) {
    printf $out "#define DWARF_%s %d\n", $xregs[$i], $i;
}
printf $out "#define DWARF_pc %d\n\n", $pcreg;

for (my $i = 0; $i < 32; $i++) {
    printf $out "#define DWARF_u%s %d\n", $xregs[$i], $i + $uregbase;
}
printf $out "#define DWARF_upc %d\n\n", $pcreg + $uregbase;

# --- macro expression encoding uleb128 and sleb128 lengths
print  $out "#define ul128len(x) ( 1 \\\n";
for (my $mb = 7; $mb < 64; $mb += 7) {
    my $mx = (1 << ($mb-1))|((1 << ($mb-1))-1);
    # > returns [0, -1]
    printf $out "\t-((x) > 0x%016x) \\\n", $mx;
}
print  $out ")\n\n";
print  $out "#define sl128len(x) (-((x) < 0)*ul128len(-(x)) -((x) >= 0)*ul128len(x))\n";

# --- macro for kernel entry (_irq) ---
print  $out ".macro cfi_enter_m\n";
print  $out "\t.cfi_signal_frame\n";
printf $out "\t.cfi_return_column %d\n", $pcreg;
printf $out "\t.cfi_register %d, %d\n", $pcreg, $pcreg + $uregbase;
for (my $i = 1; $i < 32; $i++) {
    printf $out "\t.cfi_register %d, %d\n", $i, $i + $uregbase;
}
print  $out "\t.cfi_def_cfa sp, 0\n";
print  $out ".endm\n\n";

# --- macro for topmost frame (trace terminator) ---
print  $out ".macro cfi_frame_top\n";
printf $out "\t.cfi_return_column %d\n", $pcreg;
printf $out "\t.cfi_undefined %d\n", $pcreg;
print  $out ".endm\n\n";

# --- macro to undefine all the x-registers ---
print  $out ".macro cfi_undefined_xregs\n";
for (my $i = 1; $i < 32; $i++) {
    printf $out "\t.cfi_undefined %d\n", $i;
}
print $out ".endm\n\n";

# --- macro to indicate "reg" is saved at "offset(basereg)"
# Might fancify this later...
print  $out ".macro cfi_reg_rel reg:req basereg:req offset=0\n";
print  $out "\t.cfi_escape 0x10, uleb128(\\reg), ul128len(0x70 + \\basereg) + sl128len(\\offset), uleb128(0x70 + \\basereg), sleb128(\\offset)\n";
print  $out ".endm\n\n";

print $out "#endif /* $guard */\n";
