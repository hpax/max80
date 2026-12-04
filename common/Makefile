MAKEFLAGS    += -R -r

PERL	      = perl
GENFILES      = sysvars_gen.c sysvars_gen.h iodevs.h

all: $(GENFILES)

iodevs.h: iodevs.conf ../tools/iodevs.pl
	$(PERL) ../tools/iodevs.pl h $< $@

%_gen.c %_gen.h: %.vars ../tools/sysvars.pl
	$(PERL) ../tools/sysvars.pl $< $*_gen.h $*_gen.c

clean:
	rm -rf $(GENFILES)

spotless: clean
