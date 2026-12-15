CXX = g++
PYTHON ?= python3
BUILD ?= build
CPPFLAGS += -Iinclude
CXXFLAGS ?= -O2 -g
BASE_CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
CORE := $(patsubst src/%.cpp,$(BUILD)/src/%.o,$(filter-out src/main.cpp,$(wildcard src/*.cpp)))
OBJECTS := $(CORE) $(BUILD)/src/main.o $(BUILD)/tests/core.o $(BUILD)/tests/lockstep_probe.o $(BUILD)/tests/prebuilt_decode.o

.PHONY: all lib test sanitize
all: $(BUILD)/xenarch
lib: $(BUILD)/libxenarch.a

$(BUILD)/xenarch: $(CORE) $(BUILD)/src/main.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/libxenarch.a: $(CORE)
	$(AR) rcs $@ $^

$(BUILD)/core-tests: $(BUILD)/tests/core.o $(BUILD)/libxenarch.a
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/%.o: %.cpp
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(BASE_CXXFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

test: $(BUILD)/xenarch $(BUILD)/core-tests
	$(BUILD)/core-tests
	$(BUILD)/core-tests blocks
	$(BUILD)/core-tests native
	$(BUILD)/core-tests adaptive
	$(PYTHON) tests/integration.py $(BUILD)/xenarch $(BUILD)/fixtures
	$(PYTHON) tests/aarch64_fixtures.py $(BUILD)/xenarch $(BUILD)/aarch64-fixtures

SANITIZE_TARGETS ?= test

sanitize:
	$(MAKE) BUILD=build-sanitize CXXFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie" LDFLAGS="-fsanitize=address,undefined -no-pie" $(SANITIZE_TARGETS)

-include $(OBJECTS:.o=.d)

.PHONY: benchmark
benchmark: $(BUILD)/xenarch $(BUILD)/fixtures/benchmark.elf
	PYTHONPATH=tests $(PYTHON) tools/benchmark.py $(BUILD)/xenarch $(BUILD)/fixtures/benchmark.elf

$(BUILD)/fixtures/benchmark.elf: tests/fixtures.py
	mkdir -p $(@D)
	PYTHONPATH=tests $(PYTHON) -c 'from pathlib import Path; from fixtures import benchmark; import sys; Path(sys.argv[1]).write_bytes(benchmark())' $@

QEMU_REFERENCE ?= build-tools/qemu/usr/bin/qemu-riscv64

.PHONY: lockstep
lockstep: $(BUILD)/lockstep-probe
	$(PYTHON) tests/lockstep.py $(BUILD)/lockstep-probe $(QEMU_REFERENCE) $(BUILD)/lockstep $(LOCKSTEP_ARGS)

$(BUILD)/lockstep-probe: $(CORE) $(BUILD)/tests/lockstep_probe.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

.PHONY: block-lockstep
block-lockstep: $(BUILD)/lockstep-probe
	$(PYTHON) tests/block_lockstep.py $(BUILD)/lockstep-probe $(QEMU_REFERENCE) $(BUILD)/block-lockstep

.PHONY: freestanding
freestanding: $(BUILD)/xenarch
	$(PYTHON) tests/freestanding.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(BUILD)/freestanding

ACT_ARCHIVE ?= build-tools/downloads/act-3.9.1.tar.gz

.PHONY: architectural
architectural: $(BUILD)/xenarch
	$(PYTHON) tests/architectural.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(ACT_ARCHIVE) $(BUILD)/architectural

.PHONY: benchmark-release
benchmark-release: freestanding $(BUILD)/fixtures/benchmark.elf
	PYTHONPATH=tests $(PYTHON) tools/benchmark.py $(BUILD)/xenarch $(BUILD)/fixtures/benchmark.elf 		--qemu $(QEMU_REFERENCE) --c-guest $(BUILD)/freestanding $(BENCHMARK_ARGS)

QEMU_AARCH64 ?= build-tools/qemu-arm/usr/bin/qemu-aarch64

.PHONY: aarch64-lockstep
aarch64-lockstep: $(BUILD)/lockstep-probe
	$(PYTHON) tests/aarch64_lockstep.py $(BUILD)/lockstep-probe $(QEMU_AARCH64) $(BUILD)/aarch64-lockstep

.PHONY: atomic-reference
atomic-reference: $(BUILD)/xenarch
	$(PYTHON) tests/atomic_reference.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(BUILD)/atomic-reference

.PHONY: multiarch-workloads
multiarch-workloads: $(BUILD)/xenarch
	$(PYTHON) tests/multiarch_workloads.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(BUILD)/multiarch-workloads

APP_ARCHIVES ?= build-tools/apps

.PHONY: static-app
static-app: $(BUILD)/xenarch
	$(PYTHON) tests/static_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(APP_ARCHIVES) $(BUILD)/static-app

RUNTIME_PACKAGES ?= build-tools/runtime

.PHONY: runtime-app
runtime-app: $(BUILD)/xenarch
	$(PYTHON) tests/runtime_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(APP_ARCHIVES) $(RUNTIME_PACKAGES) $(BUILD)/runtime-app

.PHONY: busybox-app
busybox-app: runtime-app
	$(PYTHON) tests/busybox_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(BUILD)/runtime-app $(RUNTIME_PACKAGES) $(BUILD)/busybox-app $(BUSYBOX_ARGS)

.PHONY: lua-app
lua-app: $(BUILD)/xenarch
	$(PYTHON) tests/lua_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(APP_ARCHIVES) $(RUNTIME_PACKAGES) $(BUILD)/lua-app

.PHONY: sqlite-app
sqlite-app: $(BUILD)/xenarch
	$(PYTHON) tests/sqlite_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(APP_ARCHIVES) $(RUNTIME_PACKAGES) $(BUILD)/sqlite-app

.PHONY: dynamic-app
dynamic-app: $(BUILD)/xenarch
	$(PYTHON) tests/dynamic_app.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(APP_ARCHIVES) $(RUNTIME_PACKAGES) $(BUILD)/dynamic-app --sbase $(DYNAMIC_APP_ARGS)

GLIBC_PACKAGES ?= build-tools/glibc-debian

.PHONY: glibc-probe
glibc-probe: $(BUILD)/xenarch $(BUILD)/prebuilt-decode
	$(PYTHON) tests/prebuilt_glibc.py $(BUILD)/xenarch $(QEMU_REFERENCE) $(QEMU_AARCH64) $(GLIBC_PACKAGES) $(BUILD)/glibc-probe --rv-decoder $(BUILD)/prebuilt-decode

$(BUILD)/prebuilt-decode: $(BUILD)/tests/prebuilt_decode.o $(BUILD)/libxenarch.a
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
