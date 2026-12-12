#!/usr/bin/perl
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
use strict;
use warnings;
use File::Temp qw(tempdir);
use Test::More;

my $dir = tempdir(CLEANUP => 1);
my $input = "$dir/input.bin";
my $header = "$dir/checksum.h";
my $patch = "$dir/sram.bin";

for my $words (1, 1024, 1025) {
    open(my $in, '>', $input) or die $!;
    binmode($in);
    print $in pack('V*', (0x12345678) x $words);
    close($in) or die $!;
    open(my $out, '>', $patch) or die $!;
    binmode($out);
    print $out "\0" x 16;
    close($out) or die $!;

    for my $limit (undef, 4 * $words, 4 * ($words + 1024)) {
	my @args = defined($limit) ? ('-l', $limit) : ();
	is(system($^X, 'checksum.pl', '-o', $header, '-p', $patch,
		  @args, $input), 0, "checksum generation succeeds");
	open(my $h, '<', $header) or die $!;
	my $text = do { local $/; <$h> };
	close($h);
	my $expected = (0x12345678 * $words) & 0xffffffff;
	my $hex = sprintf('0x%08x', $expected);
	like($text, qr/\bSDRAM_SUM \Q$hex\E\b/,
	     "all $words words included with " .
	     (defined($limit) ? "limit $limit" : "no limit"));
	open(my $p, '<', $patch) or die $!;
	binmode($p);
	my $data = do { local $/; <$p> };
	close($p);
	is(unpack('V', substr($data, 8, 4)), $expected,
	   "TCM checksum matches image");
    }
}
done_testing();
