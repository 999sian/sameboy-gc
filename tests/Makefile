# Host-side unit tests (no devkitPPC needed): make -C tests
CC      ?= cc
SHELL   := /bin/bash
CFLAGS  ?= -O1 -g
CFLAGS  += -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I../source

# The run-ahead test runs the real SameBoy core, built as the GameCube build
# and the accuracy harness build it (same GB_DISABLE_* set, -O2, -DNDEBUG).
SAMEBOY  := ../third_party/SameBoy
CORE     := gb sgb apu memory mbc timing display camera sm83_cpu joypad save_state random rumble cheats
CORE_DEFS := -DGB_INTERNAL -DGB_DISABLE_DEBUGGER -DGB_DISABLE_REWIND \
             '-DGB_VERSION="x"' '-DGB_COPYRIGHT_YEAR="x"' \
             -DNDEBUG -D_GNU_SOURCE
CORE_OBJS := $(CORE:%=core/%.o)
RA_CFLAGS := -O2 -g -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined \
             -I../source -isystem $(SAMEBOY) $(CORE_DEFS) -DSNAPSHOT_VERIFY

# Test ROMs (Tobu, uCity) and boot ROMs; the test is skipped without them.
TESTROMS ?= $(HOME)/Downloads/sameboy-gc-refs/testroms
BOOTROMS ?= $(firstword $(wildcard ../build/sameboy/bin/BootROMs) $(HOME)/Downloads/sameboy-gc-refs/SameBoy/build/bin/BootROMs)
RA_FRAMES ?= 1500

.PHONY: all clean runahead latency rewind
all: safe-file library flippy_proto_test gb_players_test gbp_mode_test sha1_test romload_test runahead latency rewind
	./flippy_proto_test
	./romload_test
	./gb_players_test
	./gbp_mode_test
	@if [ -f $(TESTROMS)/tobu.gb ] && command -v sha1sum > /dev/null; then \
		./sha1_test $(TESTROMS)/tobu.gb `sha1sum < $(TESTROMS)/tobu.gb | cut -c1-40`; \
	else \
		./sha1_test; \
	fi

sha1_test: sha1_test.c ../source/sha1.c ../source/sha1.h
	$(CC) $(CFLAGS) -o $@ sha1_test.c ../source/sha1.c

flippy_proto_test: flippy_proto_test.c ../source/flippy_proto.c ../source/flippy_proto.h
	$(CC) $(CFLAGS) -o $@ flippy_proto_test.c ../source/flippy_proto.c

gb_players_test: gb_players_test.c ../source/gb_players.c ../source/gb_players.h
	$(CC) $(CFLAGS) -o $@ gb_players_test.c ../source/gb_players.c

# Game Boy Player mode, with Open GameBoy Player's stand-ins for libogc2.
OGBP      := ../third_party/open-gameboy-player
GBP_MODE  := ../source/gbp_mode.c $(OGBP)/frontend/video/interp.c $(OGBP)/frontend/settings/tables.c \
             $(OGBP)/libgbp/src/gbp_interp.c
gbp_mode_test: gbp_mode_test.c $(GBP_MODE) $(OGBP)/app/tests/console/gccore.h
	$(CC) $(CFLAGS) -std=gnu11 -Wno-missing-field-initializers -Wno-unused-parameter -Wno-sign-compare \
		-I$(OGBP)/app/tests/console $(foreach dir,video input ui settings audio gba,-I$(OGBP)/frontend/$(dir)) \
		-I$(OGBP)/libgbp/include -isystem $(SAMEBOY) '-DGB_VERSION="x"' -o $@ gbp_mode_test.c $(GBP_MODE) -lm

# Rebuilt when the flags here change (the struct layout depends on them).
core/%.o: $(SAMEBOY)/Core/%.c $(wildcard $(SAMEBOY)/Core/*.h) Makefile
	@mkdir -p core
	$(CC) -O2 -std=gnu11 -w $(CORE_DEFS) -I$(SAMEBOY) -c -o $@ $<

SNAPSHOT := ../source/snapshot.c ../source/snapshot.h
RUNAHEAD := ../source/runahead.c ../source/runahead.h $(SNAPSHOT)
REWIND   := ../source/features/rewind_ring.c ../source/features/rewind_ring.h

romload_test: romload_test.c ../source/romfile.c ../source/romfile.h $(CORE_OBJS)
	$(CC) $(RA_CFLAGS) -I$(SAFE_DIR) -o $@ romload_test.c ../source/romfile.c $(CORE_OBJS) -lz -lm

runahead_latency: runahead_latency.c $(RUNAHEAD) $(CORE_OBJS)
	$(CC) $(RA_CFLAGS) -o $@ runahead_latency.c $(filter %.c,$(RUNAHEAD)) $(CORE_OBJS) -lm

runahead_test: runahead_test.c $(RUNAHEAD) $(CORE_OBJS)
	$(CC) $(RA_CFLAGS) -o $@ runahead_test.c $(filter %.c,$(RUNAHEAD)) $(CORE_OBJS) -lm

rewind_test: rewind_test.c $(RUNAHEAD) $(REWIND) $(CORE_OBJS)
	$(CC) $(RA_CFLAGS) -o $@ rewind_test.c $(filter %.c,$(RUNAHEAD) $(REWIND)) $(CORE_OBJS) -lm

# Tobu on DMG, CGB and SGB2, uCity on CGB, N = 1..3, all in parallel.
# The default is short; RA_FRAMES=6000 is the full check (a few minutes).
RA_JOBS := tobu.gb:dmg_boot:002 tobu.gb:cgb_boot:205 tobu.gb:sgb2_boot:101 ucity.gbc:cgb_boot:205
runahead: runahead_test
	@if [ -f $(TESTROMS)/tobu.gb ] && [ -f $(TESTROMS)/ucity.gbc ] && [ -d "$(BOOTROMS)" ]; then \
		mkdir -p logs; pids=; i=0; \
		for job in $(RA_JOBS); do \
			IFS=: read rom boot model <<< "$$job"; \
			for n in 1 2 3; do \
				i=$$((i + 1)); \
				./runahead_test $(TESTROMS)/$$rom $(BOOTROMS)/$$boot.bin $$model $(RA_FRAMES) $$n > logs/runahead-$$i.log 2>&1 & \
				pids="$$pids $$!"; \
			done; \
		done; \
		s=0; for p in $$pids; do wait $$p || s=1; done; \
		for j in $$(seq 1 $$i); do cat logs/runahead-$$j.log; done; exit $$s; \
	else \
		echo "runahead_test: skipped (needs tobu.gb and ucity.gbc in TESTROMS=$(TESTROMS) and boot ROMs in BOOTROMS)"; \
	fi

# Rewind: Tobu on DMG, CGB and SGB2, uCity on CGB and, with RGBDS, the
# clock and cartridge RAM ROM (rtcsram/) on DMG, CGB, SGB2 and SGB; each
# with the history in main RAM and in an ARAM-like store, with the clock
# counting emulated time and following the host clock. All in parallel.
RW_FRAMES ?= 3000
RW_JOBS := $(TESTROMS)/tobu.gb:dmg_boot:002 $(TESTROMS)/tobu.gb:cgb_boot:205 \
           $(TESTROMS)/tobu.gb:sgb2_boot:101 $(TESTROMS)/ucity.gbc:cgb_boot:205
RW_RTC_JOBS := rtcsram/rtcsram.gb:dmg_boot:002 rtcsram/rtcsram.gb:cgb_boot:205 \
               rtcsram/rtcsram.gb:sgb2_boot:101 rtcsram/rtcsram.gb:sgb_boot:004
rewind: rewind_test
	@if [ -f $(TESTROMS)/tobu.gb ] && [ -f $(TESTROMS)/ucity.gbc ] && [ -d "$(BOOTROMS)" ]; then \
		jobs="$(RW_JOBS)"; \
		if command -v rgbasm > /dev/null && $(MAKE) --no-print-directory -s -C rtcsram > /dev/null; then \
			jobs="$$jobs $(RW_RTC_JOBS)"; \
		else \
			echo "rewind_test: rtcsram.gb skipped (needs RGBDS)"; \
		fi; \
		mkdir -p logs; pids=; i=0; \
		for job in $$jobs; do \
			IFS=: read rom boot model <<< "$$job"; \
			for mode in ram store "ram sync" "store sync"; do \
				i=$$((i + 1)); \
				./rewind_test $$rom $(BOOTROMS)/$$boot.bin $$model $(RW_FRAMES) $$mode > logs/rewind-$$i.log 2>&1 & \
				pids="$$pids $$!"; \
			done; \
		done; \
		s=0; for p in $$pids; do wait $$p || s=1; done; \
		for j in $$(seq 1 $$i); do cat logs/rewind-$$j.log; done; exit $$s; \
	else \
		echo "rewind_test: skipped (needs tobu.gb and ucity.gbc in TESTROMS=$(TESTROMS) and boot ROMs in BOOTROMS)"; \
	fi

# Input lag with run-ahead off and 1..3, with the lag test ROM (needs RGBDS).
latency: runahead_latency
	@if command -v rgbasm > /dev/null && [ -f "$(BOOTROMS)/dmg_boot.bin" ]; then \
		$(MAKE) --no-print-directory -s -C lag && ./runahead_latency lag/lag.gb $(BOOTROMS)/dmg_boot.bin; \
	else \
		echo "runahead_latency: skipped (needs RGBDS and boot ROMs in BOOTROMS)"; \
	fi

clean:
	rm -rf romload_test safe_file_test library_test flippy_proto_test gb_players_test gbp_mode_test sha1_test runahead_test runahead_latency rewind_test core logs lag/lag.gb lag/lag.o rtcsram/rtcsram.gb rtcsram/rtcsram.o

# The shared file writer has its own test.
SAFE_DIR := ../third_party/open-gameboy-player/frontend/settings
.PHONY: safe-file
safe-file: $(SAFE_DIR)/../tests/safe_file_test.c $(SAFE_DIR)/safe_file.c
	$(CC) $(CFLAGS) -D_DEFAULT_SOURCE -I$(SAFE_DIR) -o safe_file_test $<
	./safe_file_test

.PHONY: library
library: library_test.c ../source/ui/library.c $(SAFE_DIR)/safe_file.c
	$(CC) $(CFLAGS) -D_DEFAULT_SOURCE -I$(SAFE_DIR) -I$(SAFE_DIR)/../video -o library_test $^
	./library_test

# Optional PC companion tests require Python, Pillow, cryptography and host libsodium.
.PHONY: companion
companion:
	python3 companion_test.py
