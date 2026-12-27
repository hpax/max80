s/^([^=]+_MAGIC)=/\1 0x/
s/^([^=]+_TIME)=/\1 /
t def
s/\\/\\\\/g
s/"/\\"/g
s/=/ "/
s/$/"/
: def
s/^/#define /
$a\
extern const char build_version_info[];
