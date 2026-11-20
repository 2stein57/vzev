/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -O2 -g

# Sanitizer build: `make asan` (or `make clean && make SANITIZE=1`).
# Adds AddressSanitizer + UndefinedBehaviorSanitizer and keeps frame pointers,
# which is what you want for the /api/stats SIGSEGV in calculate().
# Sanitized and normal objects must not be mixed - always clean first.
SANITIZE ?= 0
ifeq ($(SANITIZE),1)
  SAN_CFLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer -fno-common
  SAN_LDFLAGS = -fsanitize=address,undefined
endif

CXXFLAGS += $(SAN_CFLAGS)
LDFLAGS += $(SAN_LDFLAGS)

# Track header dependencies automatically: -MMD emits a .d file per object that
# lists every header it included. This is what keeps the g_vcalc layout honest -
# touching any header rebuilds every object that used it, so a stale object can
# no longer be linked against a newer header (ODR/ABI mismatch).
CXXFLAGS += -MMD -MP

# Object files
OBJS = vzev_http.o endpoint_config.o vzevdata_collection.o vzevdata.o virtual_meter.o file_util.o httplib.o
CLI_OBJS = virtual_meter_cli.o endpoint_config.o vzevdata_collection.o vzevdata.o virtual_meter.o file_util.o
HTTPLIB_SRCS = ../ctrl/httplib.cc
HTTPLIB_OBJ = httplib.o

# Default target
all: vzev_http virtual_meter_cli leg_cli

# HTTP server binary
vzev_http: $(OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ -lzstd

# Object file rules
# NOTE: keep virtual_meter.h in this list. vzev_http.cpp defines the global
# g_vcalc, so its sizeof/VirtualMeterCalculator layout is fixed by whichever
# virtual_meter.h it was compiled against. If this header changes without
# vzev_http.o being rebuilt, vzev_http.o and virtual_meter.o disagree about the
# class layout (ODR/ABI mismatch) and calculate() writes past the end of g_vcalc.
vzev_http.o: vzev_http.cpp endpoint_config.h vzevdata_collection.h vzevdata.h virtual_meter.h file_util.h
	$(CXX) $(CXXFLAGS) -I../ctrl -c -o $@ $<

endpoint_config.o: endpoint_config.cpp endpoint_config.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

vzevdata_collection.o: vzevdata_collection.cpp vzevdata_collection.h vzevdata.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

vzevdata.o: vzevdata.cpp vzevdata.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

virtual_meter.o: virtual_meter.cpp virtual_meter.h vzevdata.h vzevdata_collection.h
	$(CXX) $(CXXFLAGS) -I../ctrl -c -o $@ $<

file_util.o: file_util.cpp file_util.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

httplib.o: $(HTTPLIB_SRCS)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# CSV CLI binary
virtual_meter_cli: virtual_meter_cli.o endpoint_config.o vzevdata_collection.o vzevdata.o virtual_meter.o file_util.o
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ -lzstd

# LEG CLI binary (lokale energie gemeinschaft billing)
leg_cli: leg_cli.o endpoint_config.o vzevdata_collection.o vzevdata.o virtual_meter.o file_util.o
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ -lzstd

leg_cli.o: leg_cli.cpp virtual_meter.h endpoint_config.h vzevdata_collection.h vzevdata.h
	$(CXX) $(CXXFLAGS) -I../ctrl -c -o $@ $<

virtual_meter_cli.o: virtual_meter_cli.cpp virtual_meter.h endpoint_config.h vzevdata_collection.h vzevdata.h
	$(CXX) $(CXXFLAGS) -I../ctrl -c -o $@ $<

# Test binary
test/test_vzev: test/test_vzev.cpp endpoint_config.o vzevdata_collection.o vzevdata.o file_util.o
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ -lzstd

# Clean rebuild with sanitizers enabled.
.PHONY: asan
asan:
	$(MAKE) clean
	$(MAKE) SANITIZE=1

.PHONY: clean
clean:
	rm -f test/test_vzev vzev_http virtual_meter_cli *.o *.d

# Generated header dependencies (from -MMD). Included last so `make` knows the
# header graph before it decides what to rebuild.
-include $(wildcard *.d)
