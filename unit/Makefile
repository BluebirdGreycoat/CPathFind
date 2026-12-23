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
# distinct TUs.
SRC_SRCS := ../src/cluster.cpp

.PHONY: all clean

all: $(BIN)
	./$(BIN)

$(BIN): $(SRCS) $(SRC_SRCS)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ $(SRCS) $(SRC_SRCS)

clean:
	rm -f $(BIN)
