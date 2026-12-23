# Native Boost.Test for floodfill / cluster stages.
# Does not link cpathfind.so, start WorkerManager, or load Lua.
# Run from repo root: make -C test

CXX ?= g++
CXXFLAGS ?= -O2 -std=c++23
CPPFLAGS += -I../src
BIN := test_cluster

.PHONY: all clean

all: $(BIN)
	./$(BIN)

$(BIN): test_cluster.cpp ../src/cluster.cpp ../src/cluster.hpp ../src/floodfill.hpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ test_cluster.cpp ../src/cluster.cpp

clean:
	rm -f $(BIN)
