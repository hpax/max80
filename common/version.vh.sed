/^COMMIT_MAGIC=/s/=/ 64'h/
/^COMMIT_ID=[0-9a-f]{40}$/s/=/ 160'h/
/^COMMIT_ID=[0-9a-f]{64}$/s/=/ 256'h/
/^(AUTHOR|COMMIT)_TIME=/s/=/ 64'sd/
t def
s/\\/\\\\/g
s/"/\\"/g
s/=/ "/
s/$/"/
: def
s/^/`define /
