/^COMMIT_MAGIC=/s/=/ 32'h/
/^COMMIT_TIME=/s/=/ 32'd/
t def
s/\\/\\\\/g
s/"/\\"/g
s/=/ "/
s/$/"/
: def
s/^/`define /
