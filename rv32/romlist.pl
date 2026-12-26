#!/usr/bin/perl
#
# Mangle the output of llvm-size -B on the various ROM files in to a C header
# This runs over the .o outputs rather than the binaries, since rom.S
# adds padding.
#

use integer;
use strict;

my(@prefixes) = @ARGV;

while (defined(my $l = <STDIN>)) {
    chomp $l;
    if ($l =~ /^\s*([0-9]+)\s+0\s+0\s+\w+\s+\w+\s+(.*)$/) {
	my $r = $2;
	my $s = $1;

	foreach my $pfx (@prefixes) {
	    my $l = length($pfx);
	    if (substr($r, 0, $l) eq $pfx) {
		$r = substr($r, $l);
		$r =~ s/^\/+//;
		last;
	    }
	}

	$r =~ s/\.o$//;
	$r =~ s/[^A-Za-z0-9]+/_/g;
	printf "extern const char %s[%d];\n", $r, $s;
    }
}
