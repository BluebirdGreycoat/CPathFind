CPATHFIND_BINDIR ?= ../bin
CPATHFIND_BUILDDIR ?= .
CPATHFIND_INCLUDEDIR ?= deps
BOOST_INCLUDE ?= /usr/include
BOOST_LIBDIR ?= /usr/lib/x86_64-linux-gnu
BOOST_CONTEXT_LIB ?= boost_context
SO := $(CPATHFIND_BINDIR)/cpathfind.so
CXX ?= g++
# C++23 is the last published ISO standard; C++26 is still a working draft.
CXXFLAGS ?= -fPIC -O2 -std=c++23 -pthread
CPPFLAGS += -MMD -MP -I$(CPATHFIND_INCLUDEDIR)
ifneq ($(strip $(BOOST_INCLUDE)),)
CPPFLAGS += -I$(BOOST_INCLUDE)
endif
ifneq ($(strip $(BOOST_LIBDIR)),)
LDFLAGS += -L$(BOOST_LIBDIR)
endif
LUAJIT_CFLAGS := $(shell pkg-config --cflags luajit 2>/dev/null || pkg-config --cflags luajit-2.1 2>/dev/null || echo -I/usr/include/luajit-2.1)

# raycast_avx.cpp is an x86-64-v3 TU (AVX2+FMA+BMI); keep it off the
# baseline ISA flags. host_probe (src/deps) stays unflagged.
AVX_SRC := raycast_avx.cpp
SRCS := $(filter-out $(AVX_SRC),$(wildcard *.cpp))
AVX_OBJ := $(CPATHFIND_BUILDDIR)/raycast_avx.o
OBJS := $(patsubst %.cpp,$(CPATHFIND_BUILDDIR)/%.o,$(SRCS)) $(AVX_OBJ)
DEPS := $(OBJS:.o=.d)

.PHONY: all clean

all: $(SO)

$(SO): $(OBJS)
	mkdir -p $(CPATHFIND_BINDIR)
	$(CXX) -shared -pthread $(LDFLAGS) -o $@ $(OBJS) -l$(BOOST_CONTEXT_LIB)

$(CPATHFIND_BUILDDIR)/%.o: %.cpp
	mkdir -p $(CPATHFIND_BUILDDIR)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(LUAJIT_CFLAGS) -c -o $@ $<

$(AVX_OBJ): $(AVX_SRC)
	mkdir -p $(CPATHFIND_BUILDDIR)
	$(CXX) $(CXXFLAGS) -march=x86-64-v3 $(CPPFLAGS) $(LUAJIT_CFLAGS) -c -o $@ $<

clean:
	rm -f $(SO) $(OBJS) $(DEPS)

-include $(DEPS)
