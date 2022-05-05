/^COMMIT_MAGIC=/s/=/ 0x/
t def
s/=/ "/
s/$/"/
: def
s/^/#define /
