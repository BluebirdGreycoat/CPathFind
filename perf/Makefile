# Native raycast path microbench. Does not link cpathfind.so, start
# WorkerManager, or load Lua. Autobuild does not run this. From repo
# root: make -C perf
# Extra flags: make -C perf ARGS='--repeats 80 --scale 2'
# Less noisy timings: taskset -c 0 make -C perf

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++23 -march=x86-64-v3
CPPFLAGS += -I../src
BIN := raycast_perf
ARGS ?=

.PHONY: all clean

all: $(BIN)
	./$(BIN) $(ARGS)

$(BIN): raycast_perf.cpp ../src/raycast_avx.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ raycast_perf.cpp ../src/raycast_avx.cpp

clean:
	rm -f $(BIN)
