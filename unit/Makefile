# Native Boost.Test. Does not link cpathfind.so, start WorkerManager,
# or load Lua. Run from repo root: make -C unit

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++23 -march=x86-64-v3 -pthread
CPPFLAGS += -I../src
SRCS := $(wildcard *.cpp)
BIN := unit_tests
# Algorithm TUs the tests call. Not a wildcard: src/*.cpp is the
# library and must not be linked into this binary. Compiled in one
# g++ invocation so unit/cluster.cpp and src/cluster.cpp stay
# distinct TUs. Scan tests are header-only (scan_area, sort_aabb,
# aabb_volume); do not link find_common.cpp (FindResult::to_lua
# needs Lua). Do not link library.cpp (session unique_ptrs).
SRC_SRCS := ../src/cluster.cpp ../src/logger.cpp

.PHONY: all clean

all: $(BIN)
	./$(BIN)

$(BIN): $(SRCS) $(SRC_SRCS)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ $(SRCS) $(SRC_SRCS)

clean:
	rm -f $(BIN)
