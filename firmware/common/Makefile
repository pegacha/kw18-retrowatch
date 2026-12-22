# Host tests for the code every KW18 image shares (plain gcc and Python, no
# SDK needed). The images themselves are built in firmware/dumper and
# firmware/retrowatch, whose Makefiles take the sources from here.

BUILD_DIR = _build

HOST_CC = gcc -std=gnu99 -O2 -Wall -Wno-unused-parameter -I test/shim

# Each simulation is a target of its own, so `make -j4 test` runs them side
# by side.
test: test-restore test-update-path test-update-path-16 test-update-progress

$(BUILD_DIR):
	@mkdir -p $@

test-restore: | $(BUILD_DIR)
	$(HOST_CC) -o $(BUILD_DIR)/test_restore test/test_restore.c
	$(BUILD_DIR)/test_restore

test-update-path: | $(BUILD_DIR)
	$(HOST_CC) -o $(BUILD_DIR)/test_update_path test/test_update_path.c
	$(BUILD_DIR)/test_update_path

# RetroWatch 16's layout: its backup area sits on a 64 KB step of the bank.
test-update-path-16: | $(BUILD_DIR)
	$(HOST_CC) -DOUR_SIZE=0x135C4 -DSIGNATURE_AT=0x13008 -DBACKUP_AT=0x10000 \
		-o $(BUILD_DIR)/test_update_path_16 test/test_update_path.c
	$(BUILD_DIR)/test_update_path_16

test-update-progress: | $(BUILD_DIR)
	$(HOST_CC) -Wextra -I . -o $(BUILD_DIR)/test_update_progress \
		test/test_update_progress.c update_progress.c
	$(BUILD_DIR)/test_update_progress $(KW18_IMAGE)

# The KW18 install over SWS (tools/swsdump/swsflash.py), on the watch's own
# flash: the original dump published in firmware/stock (or another, with
#   make test-kw18 KW18_DUMP=/path/to/dump.bin).
# The RetroWatch image the catalog offers, which is the one swsflash.py writes.
KW18_DUMP ?= $(CURDIR)/../stock/kw18-flash-20261216.bin
KW18_IMAGE = ../../$(shell awk '$$1 == "retrowatch" { print $$5 }' ../images/catalog.txt)

# RetroWatch's own signature, so its folder comes before the stand-ins.
$(BUILD_DIR)/test_kw18_install: test/test_kw18_install.c restore.c restore.h ../retrowatch/image_signature.h | $(BUILD_DIR)
	gcc -std=gnu99 -O2 -Wall -Wno-unused-parameter -I ../retrowatch -I test/shim -o $@ $<

test-kw18: $(BUILD_DIR)/test_kw18_install
	@test -n "$(KW18_DUMP)" || (echo "Set KW18_DUMP to the watch's original dump"; exit 1)
	@mkdir -p $(BUILD_DIR)
	cd ../../tools/swsdump && python3 swsflash.py --plan "$(KW18_DUMP)" \
		$(CURDIR)/$(BUILD_DIR)/kw18-target.bin --image $(CURDIR)/$(KW18_IMAGE) \
		--catalog $(CURDIR)/../images/catalog.txt
	$(BUILD_DIR)/test_kw18_install $(BUILD_DIR)/kw18-target.bin $(KW18_IMAGE) "$(KW18_DUMP)"

# The update the KW18 takes next: RetroWatch 15 as swsflash.py put it on the
# watch (from the commit that published it), sending the catalog's
# RetroWatch into bank 0.
KW18_NOW_COMMIT = b4d3af1
KW18_NOW = $(BUILD_DIR)/kw18-retrowatch-15.bin

test-kw18-next: $(BUILD_DIR)/test_kw18_install
	@mkdir -p $(BUILD_DIR)
	git show $(KW18_NOW_COMMIT):firmware/images/kw18-retrowatch-15.bin > $(KW18_NOW)
	python3 make_catalog_line.py $(KW18_NOW) 15 > $(BUILD_DIR)/catalog-15.txt
	cd ../../tools/swsdump && python3 swsflash.py --plan "$(KW18_DUMP)" \
		$(CURDIR)/$(BUILD_DIR)/kw18-now.bin --image $(CURDIR)/$(KW18_NOW) \
		--catalog $(CURDIR)/$(BUILD_DIR)/catalog-15.txt
	$(BUILD_DIR)/test_kw18_install $(BUILD_DIR)/kw18-now.bin $(KW18_NOW) "$(KW18_DUMP)" $(KW18_IMAGE)

# A watch stuck in rescue mode (its update gate open, its banks unknown):
# from a copy of its flash read over Bluetooth, the catalog's RetroWatch sent
# as the rescue, its first start and its keep, with every power cut.
#   make test-kw18-rescue WATCH_FLASH=/path/to/read.bin STUCK_IMAGE=/path/to/image.bin
test-kw18-rescue: $(BUILD_DIR)/test_kw18_install
	@test -n "$(WATCH_FLASH)" -a -n "$(STUCK_IMAGE)" || (echo "Set WATCH_FLASH and STUCK_IMAGE"; exit 1)
	@mkdir -p $(BUILD_DIR)
	$(BUILD_DIR)/test_kw18_install --rescue "$(WATCH_FLASH)" "$(STUCK_IMAGE)" "$(KW18_DUMP)" $(KW18_IMAGE)

# A kept RetroWatch sent the catalog's image the normal way, from a copy of
# its flash read over Bluetooth, with every power cut. RUNNING_IMAGE is the
# packed image the watch runs (for its layout).
#   make test-kw18-update WATCH_FLASH=/path/to/read.bin RUNNING_IMAGE=/path/to/image.bin
test-kw18-update: $(BUILD_DIR)/test_kw18_install
	@test -n "$(WATCH_FLASH)" -a -n "$(RUNNING_IMAGE)" || (echo "Set WATCH_FLASH and RUNNING_IMAGE"; exit 1)
	@mkdir -p $(BUILD_DIR)
	$(BUILD_DIR)/test_kw18_install --update "$(WATCH_FLASH)" "$(RUNNING_IMAGE)" "$(KW18_DUMP)" $(KW18_IMAGE)

clean:
	rm -rf $(BUILD_DIR)

.PHONY: test test-restore test-update-path test-update-path-16 test-update-progress \
	test-kw18 test-kw18-next test-kw18-rescue test-kw18-update clean
