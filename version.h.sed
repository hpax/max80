/^COMMIT_MAGIC=/s/=/ 0x/
/^COMMIT_TIME=/s/=/ /
t def
s/\\/\\\\/g
s/"/\\"/g
s/=/ "/
s/$/"/
: def
s/^/#define /
