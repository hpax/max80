# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

common_genfiles := $(addprefix $(common)/,sysvars_gen.c sysvars_gen.h \
			iodevs.h iodevs.vh irqtable.h asmhelpers.h)

$(common)/iodevs.h: $(common)/iodevs.conf $(common)/../tools/iodevs.pl
	$(PERL) $(common)/../tools/iodevs.pl h $< $@

$(common)/iodevs.vh: $(common)/iodevs.conf $(common)/../tools/iodevs.pl
	$(PERL) $(common)/../tools/iodevs.pl v $< $@

$(common)/irqtable.h: $(common)/iodevs.conf $(common)/../tools/iodevs.pl
	$(PERL) $(common)/../tools/iodevs.pl irqh $< $@

$(common)/asmhelpers.h: $(common)/asmhelpers.pl
	cd $(common) && $(PERL) $(<F) $(@F)

$(common)/sysvars_gen.c $(common)/sysvars_gen.h &: \
		$(common)/sysvars.vars $(common)/../tools/sysvars.pl
	$(PERL) $(common)/../tools/sysvars.pl $< \
		$(common)/sysvars_gen.h $(common)/sysvars_gen.c
