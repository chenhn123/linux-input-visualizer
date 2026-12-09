# Native build:      make
# Cross build:       make ARCH=arm64          (also: armhf, riscv64, amd64)
# With a sysroot:    make ARCH=arm64 SYSROOT=/path/to/arm64-rootfs
# Several targets:   make cross-all
# Check the result:  make check ARCH=arm64

TARGET   ?= input-visualizer
CXXFLAGS ?= -O2 -Wall -Wextra
ARCH     ?= native

ifeq ($(ARCH),arm64)
  TRIPLET := aarch64-linux-gnu
else ifeq ($(ARCH),armhf)
  TRIPLET := arm-linux-gnueabihf
else ifeq ($(ARCH),riscv64)
  TRIPLET := riscv64-linux-gnu
else ifeq ($(ARCH),amd64)
  TRIPLET := x86_64-linux-gnu
else ifneq ($(ARCH),native)
  $(error Unknown ARCH '$(ARCH)': use native, arm64, armhf, riscv64 or amd64)
endif

PKG_CONFIG ?= pkg-config

ifeq ($(ARCH),native)
  OUT := $(TARGET)
else
  CXX := $(TRIPLET)-g++
  OUT := $(TARGET)-$(ARCH)
  ifdef SYSROOT
    # Headers and libraries come from a root filesystem of the target.
    export PKG_CONFIG_SYSROOT_DIR := $(SYSROOT)
    export PKG_CONFIG_LIBDIR := $(SYSROOT)/usr/lib/$(TRIPLET)/pkgconfig:$(SYSROOT)/usr/lib/pkgconfig:$(SYSROOT)/usr/share/pkgconfig
    CXXFLAGS += --sysroot=$(SYSROOT)
  else
    # Debian/Ubuntu multiarch: target libraries live in /usr/lib/<triplet>.
    export PKG_CONFIG_LIBDIR := /usr/lib/$(TRIPLET)/pkgconfig:/usr/share/pkgconfig
  endif
endif

$(OUT): main.cpp
	$(CXX) -std=c++17 $(CXXFLAGS) $< -o $@ $$($(PKG_CONFIG) --cflags --libs gtk+-3.0)

cross-all:
	for a in arm64 armhf; do $(MAKE) ARCH=$$a || exit 1; done

check: $(OUT)
	file $(OUT)

clean:
	rm -f $(TARGET) $(TARGET)-*

.PHONY: cross-all check clean
