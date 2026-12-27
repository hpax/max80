PROJECT ?= max80

replace_if_changed = ( \
	if ! cmp -s $(1) $(1).tmp 2>/dev/null; then \
		test -s $(1).tmp && mv -f $(1).tmp $(1); \
	fi; \
	rm -f $(1).tmp \
)

version_in  := $(addprefix $(common)/,version.mk)
version_sh  := $(addprefix $(common)/,version.sh)
version_gen := $(addprefix $(common)/,version.h version.vh)
iodev_pl    := $(addprefix $(common)/,iodevs.pl)
iodev_in    := $(addprefix $(common)/,iodevs.conf)
iodev_gen   := $(addprefix $(common)/,iodevs.h irqtable.h iodevs.vh ioconst.sv)
sysvars_pl  := $(addprefix $(common)/,sysvars.pl)
sysvars_in  := $(addprefix $(common)/,sysvars.vars)
sysvars_gen := $(addprefix $(common)/,sysvars_gen.h sysvars_gen.c default.txt)
asmhelp_pl  := $(addprefix $(common)/,asmhelpers.pl)
asmhelp_gen := $(addprefix $(common)/,asmhelpers.h)

common_genfiles := $(sysvars_gen) $(iodev_gen) $(asmhelp_gen) $(version_gen)

$(iodev_gen) &: $(iodev_pl) $(iodev_in)
	$(PERL) $(iodev_pl) $(iodev_in) $(iodev_gen)

$(asmhelp_gen) &: $(asmhelp_pl)
	$(PERL) $(asmhelp_pl) $(asmhelp_gen)

$(sysvars_gen) &: $(sysvars_pl) $(sysvars_in)
	$(PERL) $(sysvars_pl) $(sysvars_in) $(sysvars_gen)

.PHONY: version
version: $(version_in)

.PHONY: $(version_in)
$(version_in): $(version_sh)
	PROJECT='$(PROJECT)' $(SHELL) '$<' > '$@'.tmp && \
	$(call replace_if_changed,'$@')

$(common)/version.% : $(common)/version.%.sed $(version_in)
	sed -E -f $^ > '$@'.tmp && \
	$(call replace_if_changed,'$@')
