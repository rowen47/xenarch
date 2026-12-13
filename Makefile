CXX = g++
PYTHON ?= python3
BUILD ?= build
CPPFLAGS += -Iinclude
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
CORE := $(patsubst src/%.cpp,$(BUILD)/src/%.o,$(filter-out src/main.cpp,$(wildcard src/*.cpp)))
OBJECTS := $(CORE) $(BUILD)/src/main.o $(BUILD)/tests/core.o

.PHONY: all test sanitize
all: $(BUILD)/xenarch

$(BUILD)/xenarch: $(CORE) $(BUILD)/src/main.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/core-tests: $(CORE) $(BUILD)/tests/core.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/%.o: %.cpp
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

test: $(BUILD)/xenarch $(BUILD)/core-tests
	$(BUILD)/core-tests
	$(PYTHON) tests/integration.py $(BUILD)/xenarch $(BUILD)/fixtures

sanitize:
	$(MAKE) BUILD=build-sanitize CXXFLAGS="-O1 -g -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie" LDFLAGS="-fsanitize=address,undefined -no-pie" test

-include $(OBJECTS:.o=.d)
