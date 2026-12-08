CC      := clang
CFLAGS  := -O2 -Wall -Wextra -Werror -std=c11 -mmacosx-version-min=11.0
LDFLAGS := -lm
ARCHS   := -arch arm64 -arch x86_64

SRCS    := src/main.c src/cups_raster.c src/halftone.c src/jbig1.c
TARGET  := build/rastertoricoh150

.PHONY: all clean test pkg

all: $(TARGET)

$(TARGET): $(SRCS) src/cups_raster.h src/halftone.h src/jbig1.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(ARCHS) $(SRCS) $(LDFLAGS) -o $(TARGET)
	codesign --force --sign - $(TARGET)

test: $(TARGET)
	python3 tests/verify_against_oracle.py

pkg: $(TARGET)
	bash pkg/build_pkg.sh

clean:
	rm -rf build dist
