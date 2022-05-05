/^COMMIT_MAGIC=/s/=/ 32'h/
t def
s/=/ "/
s/$/"/
: def
s/^/`define /
