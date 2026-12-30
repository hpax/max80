
MAKEFLAGS    += -R -r

dstdir	     := $(shell pwd)
export dstdir

ARDUINO       = $(PERL) $(realpath arduino-wrapper)
ZIP	      = zip
PERL	      = perl

SKETCH	      = max80
TARGET	      = output/$(SKETCH).ino.bin
GENFILES      = $(SKETCH)/data/www.zip $(SKETCH).deps
WWW	      = www
PORT	     ?= /dev/ttyACM0

all: $(TARGET)

.PHONY: check-rpc
check-rpc:
	node --test test/rpc.js

common	     := ../common

include $(common)/rules.mk

output/%.ino.bin: $(GENFILES) $(common_genfiles)
	cd $(SKETCH) && $(ARDUINO) compile

-include $(SKETCH).deps

%.deps:
	if ! test -L '$*/src/common'; then	\
		rm -rf '$*/src/common' 2>/dev/null ; \
		mkdir -p '$*/src' && \
		cd '$*/src' && ln -sf ../../$(common) . ; \
	fi
	( echo -n 'output/$*.ino.bin: ' && \
	  find -L '$*' -type f '(' -path '$*/data/*' \
		$(patsubst %,-o -name '*.%',ino c h S cpp hpp tpp ipp) \
		')' -printf '\\\n\t%p ' && \
	  echo '' ) > '$@'

www/lang/xx: www/lang/sv xx.pl
	$(PERL) xx.pl < $< > $@.tmp && $(call replace_if_changed,$@)

.PHONY: zip
zip: zipexclude www/lang/xx
	mkdir -p zip
	if ! cmp -s $(common)/version.mk www/version 2>/dev/null; then \
		cp -f $(common)/version.mk www/version; \
	fi
	cd www && \
		TZ=GMT0 \
		$(ZIP) -9DrpX -UN=UTF8 -FS ../zip/www.zip . -x@../zipexclude

# Ugly hack but needed to avoid unnecessary rebuilds
$(SKETCH)/data/www.zip: zip
	if [ ! -f $@ ] || [ zip/$(@F) -nt $@ ]; then \
		mkdir -p $(@D) ; \
		cp -f zip/$(@F) $@; \
		rm -f build/sketch/www.c build/sketch/www.c.*; \
	fi

# Website test directory
.PHONY: webtest.d
webtest.d: zip
	rm -rf '$@'
	mkdir -p '$@'/sys
	cd '$@' && unzip ../zip/www.zip
	for f in '$(common)'/cfg/*.txt; do \
		cp -f "$$f" '$@'/sys/get$$(basename "$$f" .txt); \
	done

.PHONY: web.%
web.%: webtest.d
	cd webtest.d/sys && ln -sf ../lang/$* ./lang
	@port=$$(($$(cat .webport 2>/dev/null)+1)); \
		printf '%d\n' $$port > .webport; \
		port=$$((port+8000)); \
		python3 -m http.server $$port -d webtest.d -b localhost

.PHONY: webtest
webtest: web.sv

upload: $(TARGET)
	cd $(SKETCH) && $(ARDUINO) upload  -p $(PORT) $(SKETCH)

clean:
	rm -rf build cache zip www.zip webtest.d .webport *.deps $(GENFILES) \
		$(SKETCH)/src/common

spotless: clean
	rm -rf arduino output
