#!/usr/bin/perl

use strict;
use integer;

while (defined(my $d = <STDIN>)) {
    if ($d =~ /^(.*?)=(.*)$/) {
	my($sel, $rep) = ($1, $2);
	my $s;
	my $n = 0;
	$s = '';
	for (my $i = 0; $i < length($rep); $i++) {
	    my $c = substr($rep, $i, 1);
	    $n++ if ($c eq '<');
	    $s .= $n ? $c : 'x';
	    $n-- if ($c eq '>' && $n);
	}
	print $sel, '=', $s, "\n";
    }
}
