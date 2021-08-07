PERL = perl

all: max80.qsf

# Ugly hack, because Quartus edits max80.qsf directly
%.qsf: %.pins.qsf
	grep -v '^set_location_assignment *PIN_' $@ > $*.nopins.qsf
	cat $*.nopins.qsf $< > $@

%.pins.qsf: %.pins pin2qsf.pl
	$(PERL) pin2qsf.pl < $< > $@
