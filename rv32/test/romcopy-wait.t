#!/usr/bin/perl
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
use strict;
use warnings;
use File::Temp qw(tempdir);
use Test::More;

open(my $header, '<', 'romcopy.c') or die $!;
my $text = do { local $/; <$header> };
close($header);
my ($helper) = $text =~
    /(__early void wait_romcopy_done\(void\)\n\{.*?\n\})/s;
die "Cannot find wait_romcopy_done\n" unless defined($helper);
my $dir = tempdir(CLEANUP => 1);
open(my $source, '>', "$dir/wait.c") or die $!;
print $source <<'C';
#include <stdint.h>
#include <stdlib.h>
#define __early
#define ROMCOPY_IRQ 6
#define ROMCOPY_STATUS_DONE 1
static uint32_t mask, ROMCOPY_STATUS;
static unsigned int ticks, fences;
static uint32_t irqmask(void) { return mask; }
static void waitfor(unsigned int irq)
{
    if (irq != ROMCOPY_IRQ)
	exit(1);
    if (++ticks > 8)
	exit(1);
    if (ticks == 2)
	mask = 0;
    if (ticks == 3)
	ROMCOPY_STATUS = ROMCOPY_STATUS_DONE;
}
static void __riscv_fence_i(void) { fences++; }
C
print $source "$helper\n";
print $source <<'C';
int main(void)
{
    /* A completed transfer is not enough while the IRQ chain is enabled. */
    mask = 1U << ROMCOPY_IRQ;
    ROMCOPY_STATUS = ROMCOPY_STATUS_DONE;
    wait_romcopy_done();
    if (ticks != 2 || fences != 1)
	return 2;
    /* Later polled transfers must finish even with their IRQ masked. */
    ticks = fences = 0;
    mask = ROMCOPY_STATUS = 0;
    wait_romcopy_done();
    if (ticks != 3 || fences != 1)
	return 3;
    ticks = fences = 0;
    wait_romcopy_done();
    return ticks != 0 || fences != 1;
}
C
close($source) or die $!;
is(system($ENV{CC} || 'cc', '-std=c11', '-Wall', '-Wextra',
	  "$dir/wait.c", '-o', "$dir/wait"), 0, 'compile actual wait helper');
is(system("$dir/wait"), 0,
   'wait for IRQ chain and physical completion, then fence exactly once');
done_testing();
