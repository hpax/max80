PROJECT = max80
QU      = quartus
QSH	= $(QU)_sh
QCDB    = $(QU)_cdb
QASM    = $(QU)_asm
QCPF	= $(QU)_cpf
PERL    = perl

SRCDIRS = . ip scripts

all: output_files/$(PROJECT).asm.done

output_files/%.done: %.qsf
	$(QSH) --flow compile $<

%.deps: %.qsf scripts/qsfdeps.pl
	$(PERL) scripts/qsfdeps.pl $< $* > $@

-include $(PROJECT).deps
