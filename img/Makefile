SIZES	= 25 50 100 200
IMGS	= max80.svg
REDUCE	= -colors 4

all:
	for f in $(SIZES); do $(MAKE) SIZE=$$f imgs; done

imgs:	$(patsubst %.svg,%-$(SIZE).png,$(IMGS))

%-$(SIZE).png: %.svg
	convert -antialias -resize x$(SIZE) $<  \
		$(REDUCE) -auto-level \
		-negate -alpha copy -negate $@

clean:
	for f in $(patsubst %.svg,%,$(IMGS)); do rm -f "$$f"-*.png; done

spotless: clean


