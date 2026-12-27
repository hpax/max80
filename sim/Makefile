SUBDIRS = abc80sim

all: abc80sim

.PHONY: abc80sim
abc80sim: abc80sim/abc80

abc80sim/abc80: abc80sim/config.status
	$(MAKE) -C '$(@D)' all

abc80sim/config.status: abc80sim/configure
	cd '$(@D)' && $(SHELL) configure \
		--with-roms=../../roms --enable-modules

abc80sim/configure: abc80sim/configure.ac abc80sim/autogen.sh \
		    $(wildcard abc80sim/autoconf/m4/*.m4)
	cd '$(@D)' && $(SHELL) autogen.sh

clean spotless:
	for d in $(SUBDIRS); do $(MAKE) -C $$d; done
