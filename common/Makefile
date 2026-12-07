MAKEFLAGS    += -R -r

PERL	      = perl
GENFILES      = sysvars_gen.c sysvars_gen.h iodevs.h iodevs.vh irqtable.h

all: $(GENFILES)

GENIODEVS = ../tools/iodevs.pl

iodevs.h: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) h $< $@

iodevs.vh: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) v $< $@

irqtable.h: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) irqh $< $@

%_gen.c %_gen.h: %.vars ../tools/sysvars.pl
	$(PERL) ../tools/sysvars.pl $< $*_gen.h $*_gen.c

clean:
	rm -rf $(GENFILES)

spotless: clean
