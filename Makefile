##############################################################
# Unflash - build system (same shape as Unspin's, Unwake's and Unlog's)
# Produces the .txz package that the .plg installs
##############################################################

PLUGIN   := unflash
PLG_FILE := unflash.plg
VERSION  := $(shell date +%Y.%m.%d)
PKG_DIR  := pkg
BUILD    := build/$(PLUGIN)-$(VERSION)

# zlib (deflate, CRC-32 for the zip archives), built from source and linked statically
ZLIB_VER    := 1.3.1
ZLIB_SHA256 := 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
ZLIB_PREFIX := $(CURDIR)/build/zlib

CXX      := g++
# test hooks (paths and the clock movable by environment): 0 for the release build of a stable version
TEST_HOOKS ?= 1
CXXFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -std=c++17 -I$(ZLIB_PREFIX)/include \
            -DUNFLASH_VERSION='"$(VERSION)"' -DUNFLASH_TEST_HOOKS=$(TEST_HOOKS)
# static: nothing to match on the Unraid side
LDFLAGS  := -static -L$(ZLIB_PREFIX)/lib -lz

SRC := $(wildcard src/*.cpp)

.PHONY: all zlib build-bin package test clean update-plg update-plg-hash install-local

all: build-bin package

zlib:
	@if [ -f "$(ZLIB_PREFIX)/lib/libz.a" ]; then echo "✓ zlib $(ZLIB_VER) present"; else \
	  set -e; mkdir -p build; cd build; \
	  curl -fsSL -o zlib.tar.gz https://github.com/madler/zlib/releases/download/v$(ZLIB_VER)/zlib-$(ZLIB_VER).tar.gz; \
	  echo "$(ZLIB_SHA256)  zlib.tar.gz" | sha256sum -c --quiet; \
	  rm -rf zlib-$(ZLIB_VER); tar xzf zlib.tar.gz; cd zlib-$(ZLIB_VER); \
	  CFLAGS="-O2 -fPIC" ./configure --static --prefix=$(ZLIB_PREFIX) >/dev/null; \
	  $(MAKE) -s install >/dev/null; echo "✓ zlib $(ZLIB_VER) built"; fi

build-bin: zlib
	@echo "→ Compiling unflash"
	@mkdir -p usr/local/sbin
	@$(MAKE) --no-print-directory usr/local/sbin/unflash
	@echo "✓ unflash compiled"

usr/local/sbin/unflash: $(SRC) $(wildcard src/*.h)
	@$(CXX) $(CXXFLAGS) -o $@ $(SRC) $(LDFLAGS)
	@chmod +x $@

test: build-bin
	@bash tests/run.sh usr/local/sbin/unflash

package:
	@echo "→ Building $(PLUGIN)-$(VERSION)"
	@rm -rf $(BUILD)
	@mkdir -p $(BUILD)
	@rsync -a usr/ $(BUILD)/usr/
	@rsync -a install/ $(BUILD)/install/
	@chmod +x $(BUILD)/usr/local/sbin/unflash $(BUILD)/usr/local/emhttp/plugins/unflash/event/*
	@mkdir -p $(PKG_DIR)
	@cd $(BUILD) && \
	  tar --create --xz --owner=0 --group=0 --numeric-owner \
	      --file=../../$(PKG_DIR)/$(PLUGIN)-$(VERSION)-x86_64-1.txz \
	      install/ usr/
	@echo "✓ Package: $(PKG_DIR)/$(PLUGIN)-$(VERSION)-x86_64-1.txz"
	@$(MAKE) --no-print-directory update-plg-hash VERSION=$(VERSION)

update-plg:
	@sed -i "s|<!ENTITY version.*|<!ENTITY version   \"$(VERSION)\">|" $(PLG_FILE)
	@echo "✓ Updated .plg version to $(VERSION)"

update-plg-hash:
	@HASH=$$(sha256sum $(PKG_DIR)/$(PLUGIN)-$(VERSION)-x86_64-1.txz | cut -d' ' -f1); \
	sed -i '/<FILE Name="[^"]*&name;.txz">/,/<\/FILE>/ s|<SHA256>.*</SHA256>|<SHA256>'"$$HASH"'</SHA256>|' $(PLG_FILE); \
	echo "✓ Updated .plg SHA256 to $$HASH"

clean:
	@rm -rf build/$(PLUGIN)-* $(PKG_DIR) usr/local/sbin/unflash
	@echo "✓ Cleaned build artifacts"
