SUBDIRS = tools fw fpga

all clean spotless :
	$(MAKE) local.$@ $(SUBDIRS) goal=$@

.PHONY: $(SUBDIRS)
$(SUBDIRS):
	$(MAKE) -C $@ $(goal)

fw: tools

fpga: fw

local.all:

local.clean:
	rm -f *~ ./\#*

local.spotless: local.clean
