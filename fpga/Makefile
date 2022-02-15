MAKEFLAGS      += -R -r

PROJECT		= max80
REVISIONS	= v1 v2
VARIANTS        = jtagupd
QU        	= quartus

# Common options for all Quartus tools
QPRI    	= --lower_priority
QCPF		= $(QU)_cpf $(QPRI)
QSH		= $(QU)_sh  $(QPRI)
QSTA		= $(QU)_sta $(QPRI)
QPGM    	= $(QU)_pgm $(QPRI)

# Common options for Quartus in-flow tools
QOPT    	= --write_settings_files=off $(QPRI)
QMAP    	= $(QU)_map $(QOPT)
QFIT    	= $(QU)_fit $(QOPT)
QCDB    	= $(QU)_cdb $(QOPT)
QASM    	= $(QU)_asm $(QOPT)
QPOW    	= $(QU)_pow $(QOPT)

outdir		= output
mifdir		= mif

PERL		= perl
PYTHON		= python
SED		= sed
GZIP		= gzip

BUILDDATE      := $(shell LC_ALL=C date)

SUBDIRS     = usb
PREREQFILES = $(mifdir)/sram.mif \
	      $(foreach rev,$(REVISIONS),$(foreach coffmt,jic pof, \
		$(outdir)/$(rev).$(coffmt).cof))

alltarg := sof pof jic svf svf.gz xsvf xsvf.gz rbf rbf.gz \
	   rpd rpd.gz pow.rpt sta.rpt
allout   = $(foreach o,$(alltarg),$(outdir)/$(1).$(o))
vartarg := mif_update.rpt sof svf svf.gz rbf rbf.gz
varout   = $(foreach o,$(vartarg),$(outdir)/$(1).$(o))

sram_src = ../rv32/

.SUFFIXES:

.SECONDARY:

.DELETE_ON_ERROR:

all:
	$(MAKE) prereq
	$(MAKE) $(REVISIONS:=.targets)
	$(MAKE) $(VARIANTS)

-include $(REVISIONS:=.deps)

.PHONY: $(REVISIONS)
$(REVISIONS):
	$(MAKE) prereq
	$(MAKE) $@.targets

.PHONY: %.targets
%.targets:
	$(MAKE) $(call allout,$*)

.PHONY: $(VARIANTS)
$(VARIANTS):
	$(MAKE) $(outdir)/$@/variant.stamp

.PHONY: %.vtargets
%.vtargets:
	$(MAKE) --old-file=$(outdir)/$*.fit.rpt $(call varout,$*)

$(outdir)/%/variant.stamp: mif/%.mif \
			   $(foreach rev,$(REVISIONS),$(outdir)/$(rev).fit.rpt)
	-rm -rf var/$* $(outdir)/$*
	mkdir -p var/$* var/$*/mif $(outdir)/$*
	( cd $(outdir)/$* && ln -sf ../*.asm.rpt ../*.fit.rpt . )
	cp -alf Makefile *.deps *.qpf *.qsf db incremental_db var/$*/
	ln -f $< var/$*/mif/sram.mif
	( cd var/$* && ln -sf ../../$(outdir)/$* ./output )
	$(MAKE) -C var/$* $(REVISIONS:=.vtargets)
	echo '$(BUILDDATE)' > $@

$(outdir)/%.map.rpt: %.qsf | $(mifdir)/sram.mif
	$(QMAP) $(PROJECT) -c $*

$(outdir)/%.fit.rpt: $(outdir)/%.map.rpt
	$(QFIT) $(PROJECT) -c $*

$(mifdir)/%.bin: $(sram_src)/%.bin $(all_map_deps)
	cp -f $< $@
	printf '%s\0' '$(BUILDDATE)' >> $@

sram_depth  := 8192
sram_width  := 32
sram_stride := 1
$(mifdir)/%.mif: $(mifdir)/%.bin ../tools/bin2mif.pl
	$(PERL) ../tools/bin2mif.pl $< $@ \
		$(sram_depth) $(sram_width) $(sram_stride)

$(outdir)/%.mif_update.rpt: $(outdir)/%.fit.rpt
	[ -z '$($*_asm_deps)' ] || $(QCDB) --update_mif $(PROJECT) -c $*

$(outdir)/%.sof: $(outdir)/%.mif_update.rpt
	$(QASM) $(PROJECT) -c $*

$(outdir)/%.sta.rpt: $(outdir)/%.fit.rpt | $(outdir)/%.sof
	$(QSTA) $(PROJECT) -c $*

$(outdir)/%.pow.rpt: $(outdir)/%.sta.rpt
	$(QPOW) $(PROJECT) -c $*

$(foreach rev,$(REVISIONS),$(outdir)/$(rev).%.cof): %.cof.xml
	$(SED) -e 's/@@PROJECT@@/$(@F:.$*.cof=)/g' $< > $@

$(outdir)/%.jic: $(outdir)/%.jic.cof $(outdir)/%.sof ../rv32/dram.hex
	$(QCPF) -c $<

$(outdir)/%.pof: $(outdir)/%.pof.cof $(outdir)/%.sof
	$(QCPF) -c $<

# This produces a transient-load .svf file
$(outdir)/%.svf: $(outdir)/%.sof
	$(QCPF) -c -q 12.0MHz -g 3.3 -n p $< $@

# xsvf: compact representation of .svf; more or less a wrapper around
# the raw binary file.
$(outdir)/%.xsvf: $(outdir)/%.svf ../tools/svf2xsvf.py
	$(PYTHON) ../tools/svf2xsvf.py $< $@

# Raw Binary File, compact data for transient programming or for loading
# into flash (address 0); does *not* include the non-FPGA code; load
# ../rv32/dram.{bin,bin.gz,hex} for that.
$(outdir)/%.rbf: $(outdir)/%.sof
	$(QCPF) -c $< $@

# Raw Programmer Data, for loading into flash, includes all contents
# but is rather large if not compressed.
$(outdir)/%.rpd: $(outdir)/%.pof
	$(QCPF) -c $< $@

$(outdir)/%.gz: $(outdir)/%
	$(GZIP) -9 < $< > $@

# Prerequisite directories and files
.PHONY: prereq
prereq:
	mkdir -p $(outdir) $(mifdir)
	for d in $(SUBDIRS); do $(MAKE) -C $$d; done
	$(MAKE) $(PREREQFILES)

# Clean out SignalTap
signalclean:
	for f in *.qsf; do \
		$(PERL) -ne 'print unless (/(SIGNALTAP_FILE\b|\bENABLE_SIGNALTAP\b|\bSLD_FILE\b|SLD_NODE_)/);' < $$f > $$f.tmp && \
		mv -f $$f.tmp $$f ; \
	done

# Programming targets. Environment JTAG_CABLE can override the default,
# which is otherwise the first cable found.
rpar := )
JTAG_CABLE ?= $(shell jtagconfig --enum | sed -ne 's/^1$(rpar) //p')

# Transient programming
program-%: $(outdir)/%.sof
	$(QPGM) -c '$(JTAG_CABLE)' -m JTAG -o 'p;$(outdir)/$*.sof'

# Permanent programming in flash
flash-%: $(outdir)/%.jic
	$(QPGM) -c '$(JTAG_CABLE)' -m JTAG -i -o 'pvbi;$(outdir)/$*.jic'

%.deps: %.qsf scripts/qsfdeps.pl
	$(PERL) scripts/qsfdeps.pl $* $@ $<

clean:
	for d in $(SUBDIRS); do $(MAKE) -C $$d clean; done
	rm -rf db incremental_db var simulation/modelsim \
	greybox_tmp */greybox_tmp iodevs.vh output_files $(mifdir)
	for d in $(REVISIONS); do \
		rm -f $$d/*.rpt $$d/*.rpt $$d/*.summary $$d/*.smsg  \
		$$d/*.htm $$d/*.htm_files $$d/*.map $$d/*.eqn $$d/*.sld \
		$$d/*.done ; \
	done

spotless: clean
	for d in $(SUBDIRS); do $(MAKE) -C $$d spotless; done
	rm -rf $(outdir) $(mifdir) *.deps *~ \#*~

iodevs.vh: ../iodevs.conf ../tools/iodevs.pl
	$(PERL) ../tools/iodevs.pl v $< $@

deps: Makefile

# Verilog header dependencies
max80.sv: iodevs.vh
