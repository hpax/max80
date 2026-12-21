#!/usr/bin/perl
use strict;
use integer;
use File::Basename;
use String::Escape qw(unqqbackslash);
use Socket qw(inet_pton inet_ntop AF_INET AF_INET6 INADDR_ANY IN6ADDR_ANY);

sub c_name($) {
    my($s) = @_;

    $s =~ s/[^A-Za-z0-9_]+/_/g;
    return $s;
}

# Default values by type
sub default_val($) {
    my($type) = @_;

    if ($type =~ /^(str|tz)$/) {
	return '""';
    } elsif ($type =~ /^u?int$/) {
	return '0';
    } elsif ($type eq 'bool') {
	return 'false';
    } elsif ($type eq 'ip') {
	return '0.0.0.0';
    } elsif ($type eq 'ip6') {
	return '::';
    } elsif ($type eq 'mac') {
	return '00:00:00:00:00:00';
    } else {
	die "$0: unknown type: $type\n";
    }
}

# C byte string constant
sub cbytes(@) {
    my $n = scalar(@_);
    my $s = "(const uint8_t[$n]){";
    $s .= join(',', map { sprintf('%02x',$_) } @_);
    $s .= '}';
    return $s;
}

# Convert values to C constants
sub mangle_val_c($$) {
    my($type, $val) = @_;

    $val = default_val($type) unless (defined($val));

    if ($type eq 'ip') {
	# Note: 'ip' is not a DNS name!
	my $ip4 = inet_pton(AF_INET, $val);
	return sprintf('0x%08x', $ip4 ? unpack('N', $ip4) : 0);
    } elsif ($type eq 'ip6') {
	my $ip6 = inet_pton(AF_INET6, $val);
	if ($ip6) {
	    return cbytes(unpack('C*',$ip6));
	} else {
	    return 'NULL';
	}
    } elsif ($type eq 'mac') {
	if ($val !~ /^([0-9a-f]{1,2}:){5}[0-9a-f]{1,2}$/i) {
	    return 'NULL';	# This is not a valid MAC
	}
	my(@mac) = map { hex $_ } split(/:/, $val);
	my $unzero = 0;
	foreach my $m (@mac) {
	    $unzero |= $m;
	}
	if ($unzero) {
	    return cbytes(@mac);
	} else {
	    return 'NULL';
	}
    } else {
	# All other types are already in C format
	return $val;
    }
}

# Convert values to config format constants (getvar_tostr() format)
sub mangle_val_config($$) {
    my($type, $val) = @_;

    $val = default_val($type) unless (defined($val));

    if ($type =~ /^(str|tz)$/) {
	return unqqbackslash($val);
    } elsif ($type eq 'bool') {
	$val =~ s/^false$/0/;
	$val =~ s/^true$/1/;
	return $val;
    } elsif ($type eq 'ip') {
	my $ip4 = inet_pton(AF_INET, $val);
	return inet_ntop(AF_INET, $ip4 || INADDR_ANY);
    } elsif ($type eq 'ip6') {
	my $ip6 = inet_pton(AF_INET6, $val);
	return inet_ntop(AF_INET6, $ip6 || IN6ADDR_ANY);
    } elsif ($type eq 'mac') {
	my @mac;
	if ($val =~ /^([0-9a-f]{1,2}:){5}[0-9a-f]{1,2}$/i) {
	    @mac = map { hex($_) } split(/:/, $val);
	} else {
	    @mac = (0) x 6;	# Invalid MAC
	}
	return join(':',map { sprintf('%02x', $_) } @mac);
    } else {
	return $val;
    }
}

die "Usage: $0 infile hfile cfile cfgfile\n" unless (scalar @ARGV >= 4);

my($infile, $hfile, $cfile, $cfgfile) = @ARGV;

my $err = 0;

open(my $in, '<', $infile) or die "$0: $infile: $!\n";
my $ns;
my %vars;
my %nsprefix;

my $line = 0;
while (defined(my $l = <$in>)) {
    $line++;
    $l =~ s/^\s+//;
    $l =~ s/\s+$//;
    next if ($l =~ /^(\#.*)?$/);
    if ($l =~ /^\@(\w+)(\s+([\w\.]+))?/) {
	$ns = $1;
	if (!defined($vars{$ns})) {
	    $vars{$ns} = {};
	}
	$nsprefix{$ns} = $3;
	next;
    }

    if (!defined{$ns}) {
	print STDERR "$0:$infile:$line: variable without namespace\n";
	$err++;
	next;
    }

    my($var,$type,$defval) = split(/\s+/, $l);
    if (!defined($type)) {
	print STDERR "$0:$infile:$line: variable $var lacks type\n";
	$err++;
	next;
    }
    $vars{$ns}->{$var} = [$type, $defval];
}

close($in);

exit 1 if ($err);

my @nslist = sort keys(%vars);
my %nsfirst;
my %nscount;
my @varname = (undef);
my @varenum = ('sysvar_null');
my %vartype = ('sysvar_null' => 'SYSVAR_NULLTYPE');
my @vardef;			# Default values in C style

my $cnt = 1;
foreach my $ns (@nslist) {
    $nsfirst{$ns} = $cnt;
    foreach my $var (sort keys(%{$vars{$ns}})) {
	my($type, $defval) = @{$vars{$ns}->{$var}};
	push(@varname, $nsprefix{$ns}.$var);

	my $ename = c_name($ns.'.'.$var);
	push(@varenum, $ename);

	$vartype{$ename} = "SYSVAR_TYPE(_$type)";

	if (defined($defval)) {
	    my $cval = mangle_val_c($type, $defval);
	    push(@vardef, "\t[$ename] = { .v_$type = $cval },\n");
	}
	$cnt++;
    }
    $nscount{$ns} = $cnt - $nsfirst{$ns};
}

# --- Header file mapping the variables to C names and types ---

open(my $h, '>', $hfile) or die "$0: $hfile: $!\n";
my $htag = c_name(uc(basename($hfile)));
print $h "#ifndef $htag\n";
print $h "#define $htag\n\n";

print $h "enum sysvar_ns_enum {\n";
print $h map { "\tsysvar_ns_$_,\n" } @nslist;
print $h "\tsysvar_nscount\n};\n\n";

print $h "enum sysvar_enum {\n";
print $h map { "\t$_,\n" } @varenum;
print $h "\tsysvar_count\n};\n\n";

push(@varenum, 'sysvar_count');

print $h "\n";

# Sometimes it is convenient to have this as a preprocessor symbol
print $h "#define SYSVAR_COUNT $cnt\n\n";

print $h "extern_c const char * const sysvar_name[sysvar_count];\n";
print $h "extern_c const sysvar_type_t sysvar_types[sysvar_count];\n";
print $h "extern_c const sysvar_t sysvar_defval[sysvar_count];\n";
print $h "extern_c sysvar_t sysvar_val[sysvar_count];\n";
print $h "extern_c bool sysvar_isset[sysvar_count];\n\n";

print $h "static inline sysvar_type_t sysvar_type(size_t var)\n";
print $h "{\n";
print $h "\tif (!__builtin_constant_p(var)) {\n";
print $h "\t\tif(var >= (size_t)sysvar_count)\n";
print $h "\t\t\treturn SYSVAR_NULLTYPE;\n";
print $h "\t\telse\n";
print $h "\t\t\treturn sysvar_types[var];\n";
print $h "\t}\n\n";
print $h "\tswitch(var) {\n";
foreach my $v (@varenum) {
    next unless (defined($vartype{$v}));
    print $h "\t\tcase ", $v, ":\n";
    print $h "\t\t\treturn ", $vartype{$v}, ";\n";
}
print $h "\t\tdefault:\n";
print $h "\t\t\treturn SYSVAR_NULLTYPE;\n";
print $h "\t};\n";
print $h "}\n\n";

print $h "#endif /* $htag */\n";
close($h);

# --- C file with tables for names, types, and defaults

open(my $c, '>', $cfile) or die "$0: $cfile: $!\n";
print $c "#include \"sysvars.h\"\n\n";

printf $c "const sysvar_ns_t sysvar_ns[%d] = {\n", scalar(@nslist)+1;
foreach my $ns (@nslist) {
    printf $c "\t{ \"%s\", %d },\n", $ns, $nsfirst{$ns}, $nscount{$ns};
}
printf $c "\t{ NULL, %d }\n", $cnt;
printf $c "};\n";

print $c "const char * const sysvar_name[$cnt] = {\n";
print $c "\tNULL,\n";
foreach my $ns (@nslist) {
    print $c "\n\t/* ---- $ns ---- */\n";
    my $v_end = $nsfirst{$ns} + $nscount{$ns};
    for (my $v = $nsfirst{$ns}; $v < $v_end; $v++) {
	print $c "\t\"", $varname[$v], "\",\n";
    }
}
print $c "};\n";

print $c "const sysvar_type_t sysvar_types[$cnt] = {\n";
foreach my $v (@varenum) {
    next unless (defined($vartype{$v}));
    print $c "\t[$v] = ", $vartype{$v}, ",\n";
}
print $c "};\n";

print $c "const sysvar_t sysvar_defval[$cnt] = {\n";
print $c @vardef;
print $c "};\n";

print $c "sysvar_t sysvar_val[$cnt];\n";
print $c "bool sysvar_isset[$cnt];\n";
close($c);

# --- Default configuration file

open(my $cfg, '>', $cfgfile) or die "$0: $cfgfile: $!\n";
foreach my $ns (qw(config)) {	# Only these namespaces
    foreach my $var (sort keys(%{$vars{$ns}})) {
	my($type, $defval) = @{$vars{$ns}->{$var}};
	printf $cfg "%s=%s\n", $var, mangle_val_config($type, $defval);
    }
}
close($cfg);
