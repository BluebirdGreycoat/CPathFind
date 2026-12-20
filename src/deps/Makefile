# Host layout probe. Not the .so build; invoked from the mod-root build.sh via
# `make -C src/deps`. Writes vmanip_layout.hpp for vmanip.cpp to include.

CXX ?= g++
# Sibling Luanti checkout. Override if the engine lives elsewhere.
ENGINE_ROOT ?= /mnt/files/public/luanti
ENGINE_VOXEL := $(ENGINE_ROOT)/src/voxel.h
ENGINE_LVM := $(ENGINE_ROOT)/src/script/lua_api/l_vmanip.h
ENGINE_MAP := $(ENGINE_ROOT)/src/map.h

CPATHFIND_INCLUDEDIR ?= .
CPATHFIND_BUILDDIR ?= .
LAYOUT := $(CPATHFIND_INCLUDEDIR)/vmanip_layout.hpp
PROBE := $(CPATHFIND_BUILDDIR)/host_probe
PROBE_SRC := host_probe.cpp
LUAJIT_CFLAGS := $(shell pkg-config --cflags luajit 2>/dev/null || pkg-config --cflags luajit-2.1 2>/dev/null || echo -I/usr/include/luajit-2.1)
CXXFLAGS ?= -std=c++23 -O0 -Wno-invalid-offsetof -Wno-cpp
CPPFLAGS ?= -DMT_BUILDTARGET=2 \
	-I$(ENGINE_ROOT)/src \
	-I$(ENGINE_ROOT)/irr/include \
	-I$(ENGINE_ROOT)/src/script \
	$(LUAJIT_CFLAGS)

.PHONY: all clean

all: $(LAYOUT)

$(LAYOUT): $(PROBE_SRC) $(wildcard $(ENGINE_VOXEL) $(ENGINE_LVM) $(ENGINE_MAP))
	mkdir -p $(CPATHFIND_INCLUDEDIR) $(CPATHFIND_BUILDDIR)
	if [ ! -f "$(ENGINE_VOXEL)" ] || [ ! -f "$(ENGINE_LVM)" ] \
			|| [ ! -f "$(ENGINE_MAP)" ]; then \
		printf '%s\n' '#pragma once' '#define CPATHFIND_HAVE_HOST_LAYOUT 0' > $@; \
	else \
		$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $(PROBE) $(PROBE_SRC) && $(PROBE) $@; \
	fi

clean:
	rm -f $(LAYOUT) $(PROBE) $(LAYOUT).tmp
