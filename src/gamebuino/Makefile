# sudo snap install arduino-cli

ARDUINO_PATH=$(HOME)/.arduino15/packages/arduino
SIM_PATH=$(HOME)/Arduino/Simbuino4Web-patched/hex
SRC_PATH=mjp

# Art assets (repo-root assets/): PNGs converted to progmem bitmaps by
# tools/png2progmem.py into $(SRC_PATH)/bitmap.h + bitmap_data.cpp.
# Listed via wildcard so adding a PNG to assets/ is all it takes; keep the
# list explicit-by-convention (only assets/ PNGs, no mockups elsewhere).
ASSETS=$(wildcard ../../assets/*.png)

DEPS= \
	$(SRC_PATH)/mjp.ino \
	$(SRC_PATH)/core.h \
	$(SRC_PATH)/core.cpp \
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

build/mjp.ino.hex: $(DEPS)
	clear
	mkdir -p build bin
	$(HOME)/.local/bin/arduino-cli compile \
		--fqbn arduino:avr:uno \
		--libraries "$(HOME)/Arduino/libraries" \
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

.PHONY: all clean sim stop_sim