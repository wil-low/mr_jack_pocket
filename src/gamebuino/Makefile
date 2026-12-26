# sudo snap install arduino-cli

ARDUINO_PATH=$(HOME)/.arduino15/packages/arduino
SIM_PATH=$(HOME)/Arduino/Simbuino4Web-patched/hex
SRC_PATH=mjp

# Art assets (repo-root assets/): PNGs converted to progmem bitmaps by
# tools/png2progmem.py into $(SRC_PATH)/bitmap.h + bitmap_data.cpp.
# Listed via wildcard so adding a PNG to assets/ is all it takes; keep the
# list explicit-by-convention (only assets/ PNGs, no mockups elsewhere).
ASSETS=$(wildcard ../../assets/*.png)

# Debug build switches (make all FAST=1 SP=1 SERIAL=1 LEVEL=3):
#   FAST=1   -DMJP_FAST_SIM   short AI pauses (fast sim runs; see mjp.ino)
#   SP=1     -DMJP_SP_PROBE    track the AI's worst-case stack headroom
#   SERIAL=1 -DMJP_SIM_SERIAL  AI-playback logs to the sim serial console
#   LEVEL=n  -DAI_LEVEL=n      AI search level (default 4; stack probe)
#   SEED=1   -DMJP_FIXED_SEED  fixed dev seed (reproducible sim runs)
#   ARITH=1  -DMJP_MOVE_ARITH  arithmetic move decoder (fallback; the
#                              progmem table is the default)
#   AIBATTLE=1  -DMJP_AUTO_AI  boot straight into an AI-vs-AI game,
#                              buttons ignored (headless measurement runs)
#   NN=1     -DMJP_NN          compile the NN policy head (level 7) into
#                              the game — OFF by default, so the shipped
#                              sketch carries no net weights/inference
#                              (use with LEVEL=7 to actually play it)
#   CAND=1   -DMJP_CANDIDATE_ROLLOUT (default; CAND=0 disables it)
#                              per-candidate Investigator rollout (level 8);
#                              Jack stays at LEVEL
# -mrelax -mcall-prologues: flash trims (measured in another project,
# doc/ChatGPT-flash1.md there). Must reach compile AND link — the AVR
# core builds with -flto, so the link step re-emits code; EXTRA_FLAGS is
# therefore passed to the c/cpp/elf properties as well. (-maccumulate-args
# was measured here: no effect on this sketch.)
CAND ?= 1
EXTRA_FLAGS=-mrelax -mcall-prologues
ifeq ($(FAST),1)
EXTRA_FLAGS += -DMJP_FAST_SIM
endif
ifeq ($(SP),1)
EXTRA_FLAGS += -DMJP_SP_PROBE
endif
ifeq ($(SERIAL),1)
EXTRA_FLAGS += -DMJP_SIM_SERIAL
endif
ifneq ($(LEVEL),)
EXTRA_FLAGS += -DAI_LEVEL=$(LEVEL)
endif
ifeq ($(SEED),1)
EXTRA_FLAGS += -DMJP_FIXED_SEED
endif
ifeq ($(ARITH),1)
EXTRA_FLAGS += -DMJP_MOVE_ARITH
endif
ifeq ($(AIBATTLE),1)
EXTRA_FLAGS += -DMJP_AUTO_AI
endif
ifeq ($(NN),1)
EXTRA_FLAGS += -DMJP_NN
endif
ifeq ($(CAND),1)
EXTRA_FLAGS += -DMJP_CANDIDATE_ROLLOUT
endif

DEPS= \
	$(SRC_PATH)/mjp.ino \
	$(SRC_PATH)/core.h \
	$(SRC_PATH)/core.cpp \
	$(SRC_PATH)/ai.h \
	$(SRC_PATH)/ai.cpp \
	$(SRC_PATH)/nnfeat.h \
	$(SRC_PATH)/nnfeat.cpp \
	$(SRC_PATH)/nn.h \
	$(SRC_PATH)/nn.cpp \
	$(SRC_PATH)/nn_weights.h \
	$(SRC_PATH)/nn_tables.h \
	$(SRC_PATH)/progmem.h \
	$(SRC_PATH)/bitmap.h \
	$(SRC_PATH)/bitmap_data.cpp

all: bin/MJP.HEX

# Regenerate the bitmap header/data whenever the art changes. Skipped
# while assets/ is empty (the script needs at least one PNG).
ifneq ($(ASSETS),)
$(SRC_PATH)/bitmap.h $(SRC_PATH)/bitmap_data.cpp: $(ASSETS) ../../tools/png2progmem.py
	cd ../.. && python3 tools/png2progmem.py -o src/gamebuino/mjp/bitmap.h \
		$(patsubst ../../%,%,$(ASSETS))
else
# No art yet: create empty placeholders so DEPS and the sketch's
# #include "bitmap.h" keep working until the first PNG lands in assets/.
$(SRC_PATH)/bitmap.h:
	printf '#ifndef MJP_BITMAP_H\n#define MJP_BITMAP_H\n\n#endif  // MJP_BITMAP_H\n' > $@

$(SRC_PATH)/bitmap_data.cpp:
	printf '// no art yet\n' > $@
endif

clean:
	rm -rf bin/MJP.HEX build/*

# Rebuild whenever the debug switches change: the stamp records the flag
# set; on a change it also drops arduino-cli's cached objects, since a
# reused build dir silently keeps the PREVIOUS flags (the stale-hex trap
# — the size report is the tell).
build/flags.stamp: force
	mkdir -p build
	@printf '%s\n' '$(EXTRA_FLAGS)' > $@.tmp
	@if cmp -s $@.tmp $@ 2>/dev/null; then rm -f $@.tmp; \
	 else rm -f build/*.o build/*.elf build/*.hex build/sketch/*.o; \
	 mv $@.tmp $@; fi

force: ;

build/mjp.ino.hex: build/flags.stamp $(DEPS)
	mkdir -p build bin
	$(HOME)/.local/bin/arduino-cli compile \
		--fqbn arduino:avr:uno \
		--libraries "$(HOME)/Arduino/libraries" \
		--build-property "build.extra_flags=$(EXTRA_FLAGS)" \
		--build-property "compiler.c.extra_flags=$(EXTRA_FLAGS)" \
		--build-property "compiler.cpp.extra_flags=$(EXTRA_FLAGS)" \
		--build-property "compiler.c.elf.extra_flags=$(EXTRA_FLAGS)" \
		--build-path build \
		$(SRC_PATH)

bin/MJP.HEX: build/mjp.ino.hex
	cp build/mjp.ino.hex bin/MJP.HEX
	cp build/mjp.ino.hex $(SIM_PATH)/

sim: bin/MJP.HEX stop_sim
	cd $(HOME)/Arduino/Simbuino4Web-patched && bash start.sh &
	xdg-open http://localhost:8000/Index.html?hex=hex/mjp.ino.hex &

stop_sim:
	fuser -k 8000/tcp || true

.PHONY: all clean sim stop_sim force