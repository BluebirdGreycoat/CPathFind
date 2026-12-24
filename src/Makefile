CPATHFIND_BINDIR ?= ../bin
CPATHFIND_BUILDDIR ?= .
CPATHFIND_INCLUDEDIR ?= deps
BOOST_INCLUDE ?= /usr/include
BOOST_LIBDIR ?= /usr/lib/x86_64-linux-gnu
BOOST_CONTEXT_LIB ?= boost_context
SO := $(CPATHFIND_BINDIR)/cpathfind.so
CXX ?= g++
# C++23 is the last published ISO standard; C++26 is still a working draft.
# x86-64-v3 (AVX2+FMA+BMI) is the library ISA. host_probe (src/deps)
# stays unflagged so engine offsetof/sizeof are not ABI-shifted.
CXXFLAGS ?= -fPIC -O2 -std=c++23 -pthread -march=x86-64-v3
CPPFLAGS += -MMD -MP -I$(CPATHFIND_INCLUDEDIR)
ifneq ($(strip $(BOOST_INCLUDE)),)
CPPFLAGS += -I$(BOOST_INCLUDE)
endif
ifneq ($(strip $(BOOST_LIBDIR)),)
LDFLAGS += -L$(BOOST_LIBDIR)
endif
LUAJIT_CFLAGS := $(shell pkg-config --cflags luajit 2>/dev/null || pkg-config --cflags luajit-2.1 2>/dev/null || echo -I/usr/include/luajit-2.1)

SRCS := $(wildcard *.cpp)
OBJS := $(patsubst %.cpp,$(CPATHFIND_BUILDDIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

.PHONY: all clean

all: $(SO)

$(SO): $(OBJS)
	mkdir -p $(CPATHFIND_BINDIR)
	$(CXX) -shared -pthread $(LDFLAGS) -o $@ $(OBJS) -l$(BOOST_CONTEXT_LIB)

$(CPATHFIND_BUILDDIR)/%.o: %.cpp
	mkdir -p $(CPATHFIND_BUILDDIR)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(LUAJIT_CFLAGS) -c -o $@ $<

clean:
	rm -f $(SO) $(OBJS) $(DEPS)

-include $(DEPS)
