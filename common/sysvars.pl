#!/usr/bin/perl
use strict;
use integer;
use File::Basename;
use File::Spec;
use String::Escape qw(qqbackslash unqqbackslash);
use Socket qw(inet_pton inet_ntop AF_INET AF_INET6 INADDR_ANY IN6ADDR_ANY);
use Digest::SHA;

# ----------------------------------------------------------------------------
# Mangling functions for various types
# ----------------------------------------------------------------------------

# Pass through (no mangling needed)
sub mangle_passthrough($) {
    return @_[0];
}

# Format as an integer
sub mangle_int($) {
    my($val) = @_;
    $val =~ s/\..*$//;
    my $neg = $val =~ /^-/;
    $val =~ s/^[+-]//;
    $val = oct($val) if ($val =~ /^0/);
    return $neg ? 0 - $val : 0 + $val;
}
# Same, but strictly unsigned
sub mangle_uint($) {
    my($val) = @_;
    $val =~ s/\..*$//;
    $val = oct($val) if ($val =~ /^0/);
    return 0 + $val;
}
# Boolean values in all accepted forms
sub bool_val($) {
    my($val) = @_;
    return $val =~ /^[1tyjs]/i ? 1 : 0;
}

# Return true if all entries in an array are zero
sub allzero(@) {
    foreach my $n (@_) {
	return 0 if ($n != 0);
    }
    return 1;
}

# Convert values to C constants

# Convert and array of bytes to a C99 byte array constant
sub cbytes(@) {
    if (allzero(@_)) {
	return 'SYSVAR_NULLBUF';
    } else {
	my $n = scalar(@_);
	my $s = "(const uint8_t[$n]){";
	$s .= join(',', map { sprintf('0x%02x',$_) } @_);
	$s .= '}';
	return $s;
    }
}

sub mangle_c_bool($) {
    my($val) = @_;
    return bool_val($val) ? 'true' : 'false';
}
sub mangle_c_str($) {
    my($val) = @_;
    $val = unqqbackslash($val);
    return qqbackslash($val);
}
sub mangle_c_ip($) {
    my($val) = @_;

    my $ip4 = inet_pton(AF_INET, $val);
    return sprintf('0x%08x', $ip4 ? unpack('V', $ip4) : 0);
}
sub mangle_c_ip6($) {
    my($val) = @_;
    my $ip6 = inet_pton(AF_INET6, $val);
    return 'SYSVAR_NULLBUF' if (!$ip6);
    return cbytes(unpack('C*', $ip6));
}

sub mangle_c_mac($) {
    my($val) = @_;
    my(@mac) = (0) x 6;
    if ($val =~ /^([0-9a-f]{1,2}:){5}[0-9a-f]{1,2}$/i) {
	@mac = map { hex $_ } split(/:/, $val);
    }
    return cbytes(@mac);
}

# Convert values to config format constants (getvar_tostr() format)
sub mangle_cfg_bool($) {
    my ($val) = @_;
    # true and false *are* valid, but 0 and 1 are canonical
    return '0' if ($val eq 'false');
    return '1' if ($val eq 'true');
    return $val;
}
sub mangle_cfg_ip($) {
    my($val) = @_;
    my $ip4 = inet_pton(AF_INET, $val);
    return inet_ntop(AF_INET, $ip4 || INADDR_ANY);
}
sub mangle_cfg_ip6($) {
    my($val) = @_;
    my $ip6 = inet_pton(AF_INET6, $val);
    return inet_ntop(AF_INET6, $ip6 || IN6ADDR_ANY);
}
sub mangle_cfg_mac($) {
    my($val) = @_;
    my @mac = (0) x 6;
    if ($val =~ /^([0-9a-f]{1,2}:){5}[0-9a-f]{1,2}$/i) {
	@mac = map { hex($_) } split(/:/, $val);
    }
    return join(':',map { sprintf('%02x', $_) } @mac);
}

# Valid types and their default and mangles
my %types_defaults = (		# Auto-inserted values unless overridden
    def => '',
    c   => \&mangle_passthrough,
    cfg => \&mangle_passthrough
);

my %types = (
    'bool' => {
	def => 'false',
	c   => \&mangle_c_bool,
	cfg => \&bool_val
    },
    'str'  => {
	c   => \&mangle_c_str,
	cfg => \&unqqbackslash
    },
    'tz'   => {		# Really just a special case of string
	c   => \&mangle_c_str,
	cfg => \&unqqbackslash
    },
    'int'  => {
	def => 0,
	c   => \&mangle_int,
	cfg => \&mangle_int,
    },
    'uint' => {
	def => 0,
	c   => \&mangle_uint,
	cfg => \&mangle_uint,
    },
    'ip'   => {
	c   => \&mangle_c_ip,
	cfg => \&mangle_cfg_ip
    },
    'ip6'  => {
	c =>   \&mangle_c_ip6,
	cfg => \&mangle_cfg_ip6
    },
    'mac'  => {
	c =>   \&mangle_c_mac,
	cfg => \&mangle_cfg_mac
    }
);

foreach my $type (keys %types) {
    my $t = $types{$type};
    foreach my $def (keys %types_defaults) {
	$t->{$def} = $types_defaults{$def} unless (exists($t->{$def}));
    }
}

# Convert a name to a valid C symbol
sub c_name($) {
    my($s) = @_;

    $s =~ s/[^A-Za-z0-9_]+/_/g;
    return $s;
}

die "Usage: $0 infile hfile cfile cfgdir\n" unless (scalar @ARGV >= 4);

my($infile, $hfile, $cfile, $cfgdir) = @ARGV;

my $err = 0;

open(my $in, '<', $infile) or die "$0: $infile: $!\n";
my %vars;
my $ns;			# Current namespace
my $prefix;		# Current optional prefix

# Syntax:
#
# @namespace [prefix]
# varname type [default]
# ...
#
# "prefix" is attached to the beginning of all "varname"s that follows.
# Multiple @namespace sections are permitted for the same namespace,
# each of which can have different prefixes if desired.
# If a prefix is specified, a dot separator is appended.
#
# Lines beginning with # are comments.
#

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
	$prefix = $3 || '';
	# If the prefix is not empty and doesn't end in ".", append one
	$prefix =~ s/([^\.])$/$1./;
	next;
    }

    if (!defined($ns)) {
	print STDERR "$0:$infile:$line: variable without namespace\n";
	$err++;
	next;
    }

    my($var,$type,$val) = split(/\s+/, $l, 3);
    $var = $prefix.$var;

    if (!defined($type) || !defined($types{$type})) {
	print STDERR "$0:$infile:$line: $ns.$var: ",
	    $type ne '' ? "invalid type $type" : "missing type",
	    "\n";
	$err++;
	next;
    }

    $val = $types{$type}->{'def'} unless (defined($val));
    $vars{$ns}->{$var} = [$type, $val];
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
my $sha = Digest::SHA->new(256);

my $cnt = 1;
foreach my $ns (@nslist) {
    $nsfirst{$ns} = $cnt;
    foreach my $var (sort keys(%{$vars{$ns}})) {
	my($type, $val) = @{$vars{$ns}->{$var}};
	push(@varname, $var);

	my $fullname = $ns.'.'.$var;
	my $ename = c_name($fullname);
	push(@varenum, $ename);

	$vartype{$ename} = "SYSVAR_TYPE(_$type)";
	$sha->add("$fullname $type\n");

	my $cval = $types{$type}->{'c'}->($val);
	push(@vardef, "\t[$ename] = { .v_$type = $cval },\n");
	$cnt++;
    }
    $nscount{$ns} = $cnt - $nsfirst{$ns};
}

my $dx = $sha->hexdigest;

# --- Header file mapping the variables to C names and types ---

open(my $h, '>', $hfile) or die "$0: $hfile: $!\n";
my $htag = c_name(uc(basename($hfile)));
print $h "#ifndef $htag\n";
print $h "#define $htag\n\n";
# Include the digest in the symbol so header/source mismatches fail to link.
printf $h "extern_c const uint32_t sysvar_hash_%s[%d];\n", $dx, 256/32;
print $h "#define SYSVAR_HASH sysvar_hash_$dx\n\n";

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

foreach my $type (sort keys %types) {
    print $h "SYSVAR_DEFTYPE(_$type)\n";
}
print $h "\n";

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
printf $c "const uint32_t sysvar_hash_%s[%d] = {\n", $dx, 256/32;
print $c map { "0x$_," } unpack('(A8)*', $dx);
print $c "\n};\n\n";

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

# --- Default config/status files

mkdir($cfgdir);
foreach my $ns (@nslist) {
    my $cfgfile = File::Spec->catfile($cfgdir, $ns.'.txt');
    open(my $cfg, '>', $cfgfile) or die "$0: $cfgfile: $!\n";
    foreach my $var (sort keys(%{$vars{$ns}})) {
	my($type, $val) = @{$vars{$ns}->{$var}};
	print $cfg $var, '=', $types{$type}->{'cfg'}->($val), "\n";
    }
    close($cfg);
}
