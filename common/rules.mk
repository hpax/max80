# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

iodev_gen   := $(addprefix $(common)/,iodevs.h irqtable.h iodevs.vh ioconst.sv)
iodev_pl    := $(addprefix $(common)/,iodevs.pl)
iodev_in    := $(addprefix $(common)/,iodevs.conf)
sysvars_gen := $(addprefix $(common)/,sysvars_gen.h sysvars_gen.c default.txt)
sysvars_pl  := $(addprefix $(common)/,sysvars.pl)
sysvars_in  := $(addprefix $(common)/,sysvars.vars)
asmhelp_gen := $(addprefix $(common)/,asmhelpers.h)
asmhelp_pl  := $(addprefix $(common)/,asmhelpers.pl)

common_genfiles := $(sysvars_gen) $(iodev_gen) $(asmhelp_gen)

$(iodev_gen) &: $(iodev_pl) $(iodev_in)
	$(PERL) $(iodev_pl) $(iodev_in) $(iodev_gen)

$(asmhelp_gen) &: $(asmhelp_pl)
	$(PERL) $(asmhelp_pl) $(asmhelp_gen)

$(sysvars_gen) &: $(sysvars_pl) $(sysvars_in)
	$(PERL) $(sysvars_pl) $(sysvars_in) $(sysvars_gen)
