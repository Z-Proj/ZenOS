APP  = harp
REPO ?= https://github.com/Rishies2010/Harp
REF  ?= main
WORK := $(abspath ../../temp/$(APP))

all install: fetch
	$(MAKE) -C $(WORK) $@

fetch:
	mkdir -p $(WORK)
	git -C $(WORK) init -q
	git -C $(WORK) fetch -q --depth 1 $(REPO) $(REF)
	git -C $(WORK) checkout -q -f FETCH_HEAD

clean:
	rm -rf $(WORK)

.PHONY: all install fetch clean
