# Native raycast path microbench. Does not link cpathfind.so, start
# WorkerManager, or load Lua. Autobuild does not run this. From repo
# root: make -C perf
# Extra flags: make -C perf ARGS='--repeats 80 --scale 2'
# Less noisy timings: taskset -c 0 make -C perf

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++23
CPPFLAGS += -I../src
BIN := raycast_perf
AVX_SRC := ../src/raycast_avx.cpp
AVX_OBJ := raycast_avx.o
ARGS ?=

.PHONY: all clean

all: $(BIN)
	./$(BIN) $(ARGS)

$(AVX_OBJ): $(AVX_SRC)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -march=x86-64-v3 -c -o $@ $<

$(BIN): raycast_perf.cpp $(AVX_OBJ)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ raycast_perf.cpp $(AVX_OBJ)

clean:
	rm -f $(BIN) $(AVX_OBJ) $(AVX_OBJ:.o=.d)
