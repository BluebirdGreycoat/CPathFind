# Native Boost.Test. Does not link cpathfind.so, start WorkerManager,
# or load Lua. Run from repo root: make -C unit

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++23
CPPFLAGS += -I../src
SRCS := $(wildcard *.cpp)
BIN := unit_tests
# Algorithm TUs the tests call. Not a wildcard: src/*.cpp is the
# library and must not be linked into this binary. Compiled in one
# g++ invocation so unit/cluster.cpp and src/cluster.cpp stay
# distinct TUs. Scan tests are header-only (scan_area, sort_aabb,
# aabb_volume); do not link find_common.cpp (FindResult::to_lua
# needs Lua). raycast_avx.cpp is a separate x86-64-v3 object so the
# rest of the harness stays on the baseline ISA.
SRC_SRCS := ../src/cluster.cpp
AVX_SRC := ../src/raycast_avx.cpp
AVX_OBJ := raycast_avx.o

.PHONY: all clean

all: $(BIN)
	./$(BIN)

$(AVX_OBJ): $(AVX_SRC)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -march=x86-64-v3 -c -o $@ $<

$(BIN): $(SRCS) $(SRC_SRCS) $(AVX_OBJ)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ $(SRCS) $(SRC_SRCS) $(AVX_OBJ)

clean:
	rm -f $(BIN) $(AVX_OBJ) $(AVX_OBJ:.o=.d)
