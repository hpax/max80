# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

MAKEFLAGS    += -R -r

PERL	      = perl
common	      := .

.PHONY: all clean spotless
all:

include $(common)/rules.mk
all: $(common_genfiles)

clean:
	rm -f $(common_genfiles) .*.d *.o

spotless: clean
