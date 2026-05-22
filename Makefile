# Makefile for lob-engine.
#
# Targets:
#   make            -- build demo, tests, and bench (release flags)
#   make test       -- run the test runner
#   make bench      -- run the C++ benchmark
#   make bench-py   -- run the Python reference benchmark
#   make clean      -- remove build artifacts
#
# Works with mingw32-make on MSYS2 (Windows) or GNU make on Linux/Mac.

CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O3 -march=native -Wall -Wextra -Wpedantic
LDFLAGS  ?=

SRC_DIR   := src
TEST_DIR  := tests
BENCH_DIR := bench
BUILD_DIR := build

LOB_SRCS := $(SRC_DIR)/lob.cpp
LOB_OBJ  := $(BUILD_DIR)/lob.o

DEMO_BIN  := $(BUILD_DIR)/demo
TEST_BIN  := $(BUILD_DIR)/test_lob
BENCH_BIN := $(BUILD_DIR)/bench

.PHONY: all test bench bench-py clean

all: $(DEMO_BIN) $(TEST_BIN) $(BENCH_BIN)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(LOB_OBJ): $(LOB_SRCS) $(SRC_DIR)/lob.hpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $(LOB_SRCS) -o $@

$(DEMO_BIN): $(SRC_DIR)/demo.cpp $(LOB_OBJ) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SRC_DIR)/demo.cpp $(LOB_OBJ) -o $@ $(LDFLAGS)

$(TEST_BIN): $(TEST_DIR)/test_lob.cpp $(LOB_OBJ) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(TEST_DIR)/test_lob.cpp $(LOB_OBJ) -o $@ $(LDFLAGS)

$(BENCH_BIN): $(BENCH_DIR)/bench.cpp $(LOB_OBJ) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(BENCH_DIR)/bench.cpp $(LOB_OBJ) -o $@ $(LDFLAGS)

test: $(TEST_BIN)
	@./$(TEST_BIN)

bench: $(BENCH_BIN)
	@./$(BENCH_BIN)

bench-py:
	@python $(BENCH_DIR)/bench.py

clean:
	@rm -rf $(BUILD_DIR)
