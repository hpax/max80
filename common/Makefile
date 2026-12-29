MAKEFLAGS    += -R -r

PERL	      = perl
common	      := .

.PHONY: all clean spotless
all:

include $(common)/rules.mk
all: $(common_genfiles)

clean:
	rm -f $(common_genfiles) $(common)/.*.d $(common)/*.o $(common)/cfg

spotless: clean
	-[ -d ../.git ] && rm -f $(common)/version.mk
