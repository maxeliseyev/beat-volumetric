CONFIG ?= release
# RUST=ON or RUST=OFF switches the Rust core (docs/decisions/0002-rust-core.md);
# unset keeps what the build directory was configured with (OFF by default).
RUST ?=
CONFIGURE_FLAGS := $(if $(RUST),-DBEAT_LEVELER_RUST=$(RUST))

.PHONY: all debug configure build test bench app release-dmg rust-header

all: test

debug:
	$(MAKE) CONFIG=debug all

configure:
	cmake --preset $(CONFIG) $(CONFIGURE_FLAGS)

build: configure
	cmake --build --preset $(CONFIG)

test: build
	ctest --preset $(CONFIG)

bench: build
	cmake "-DRUNNER=$(CURDIR)/build/$(CONFIG)/tools/beat_leveler_runner" "-DOUTPUT_DIR=$(CURDIR)/build/$(CONFIG)/bench" -P scripts/bench.cmake

app: configure
	CONFIG=$(CONFIG) scripts/package-macos.sh

release-dmg: configure
	CONFIG=$(CONFIG) scripts/package-macos.sh --notarize

rust-header:
	scripts/rust-header.sh
