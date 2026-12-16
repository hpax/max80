MAKEFLAGS    += -R -r

PERL	      = perl
GENFILES      = sysvars_gen.c sysvars_gen.h \
		iodevs.h iodevs.vh irqtable.h \
		asmhelpers.h

# $(common) allows these dependencies to be referenced from other directories
gendep	  = @printf '%s\n' '$$(common)/$@ : $(patsubst %,$$(common)/%,$^)' \
	    > .$@.d

all: $(GENFILES)
	$(gendep)

GENIODEVS = ../tools/iodevs.pl

iodevs.h: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) h $< $@
	$(gendep)

iodevs.vh: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) v $< $@
	$(gendep)

irqtable.h: iodevs.conf $(GENIODEVS)
	$(PERL) $(GENIODEVS) irqh $< $@
	$(gendep)

# Generated asm helper macros
asmhelpers.h: asmhelpers.pl
	$(PERL) $< $@
	$(gendep)

# Sysvars files
%_gen.c %_gen.h: %.vars ../tools/sysvars.pl
	$(PERL) ../tools/sysvars.pl $< $*_gen.h $*_gen.c
	$(gendep)

clean:
	rm -rf $(GENFILES) .*.d

spotless: clean
