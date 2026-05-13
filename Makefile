# ---------------------------------------------------------------------------
# Makefile for LOC — WSL/Linux C++17 build
#
# Targets:
#   loc          — main binary
#   loc_service  — service binary
#   test         — build and run all test suites
#   clean        — remove build artifacts
#   tsan         — rebuild with ThreadSanitizer for data-race detection
#   install      — install binaries to PREFIX (default: /usr/local/bin)
#   uninstall    — remove installed binaries
#   help         — show available targets
# ---------------------------------------------------------------------------

SHELL := /bin/bash

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2 -pthread -Iinclude
LDFLAGS  ?= -pthread

SHARED_DIR := ../shared
SHARED_SRCS := $(SHARED_DIR)/platform.c $(SHARED_DIR)/strbuilder.c $(SHARED_DIR)/common.c

SRC_DIR    := src
SRC_CPPS   := $(wildcard $(SRC_DIR)/*.cpp)

LOC_SRCS   := loc.cpp $(SRC_CPPS)
SVC_SRCS   := loc_service.cpp $(SRC_CPPS)

LOC_OBJS    := $(LOC_SRCS:.cpp=.o) $(SHARED_SRCS:.c=.o)
SVC_OBJS    := $(SVC_SRCS:.cpp=.o) $(SHARED_SRCS:.c=.o)

# Test executables
TEST_DIR    := tests
TEST_CPPS   := $(wildcard $(TEST_DIR)/test_phase*.cpp) $(wildcard $(TEST_DIR)/*race*.cpp)
TEST_UTIL   := $(TEST_DIR)/test_util.cpp
TEST_OBJDIR := $(TEST_DIR)/obj

# Phase 1: arena + index + persist + platform
PHASE1_SRCS := $(TEST_DIR)/test_phase1.cpp \
               $(SRC_DIR)/loc_arena.cpp $(SRC_DIR)/loc_index.cpp \
               $(SRC_DIR)/loc_persist.cpp $(SRC_DIR)/loc_platform.cpp \
               $(SHARED_DIR)/platform.c $(SHARED_DIR)/strbuilder.c $(SHARED_DIR)/common.c

# Phase 2: scanner + builder + manifest + persist + index + arena + platform
PHASE2_SRCS := $(TEST_DIR)/test_phase2.cpp \
               $(SRC_DIR)/loc_scanner.cpp $(SRC_DIR)/loc_builder.cpp \
               $(SRC_DIR)/loc_manifest.cpp $(SRC_DIR)/loc_persist.cpp \
               $(SRC_DIR)/loc_index.cpp $(SRC_DIR)/loc_arena.cpp \
               $(SRC_DIR)/loc_platform.cpp $(TEST_UTIL) \
               $(SHARED_DIR)/platform.c $(SHARED_DIR)/strbuilder.c $(SHARED_DIR)/common.c

# Phase 3-6: full stack including agent, IPC, service, watcher, JSON
PHASE_CORE := $(SRC_DIR)/loc_agent.cpp $(SRC_DIR)/loc_ipc.cpp \
              $(SRC_DIR)/loc_service_runtime.cpp $(SRC_DIR)/loc_json.cpp \
              $(SRC_DIR)/loc_watcher.cpp $(SRC_DIR)/loc_builder.cpp \
              $(SRC_DIR)/loc_scanner.cpp $(SRC_DIR)/loc_manifest.cpp \
              $(SRC_DIR)/loc_persist.cpp $(SRC_DIR)/loc_index.cpp \
              $(SRC_DIR)/loc_arena.cpp $(SRC_DIR)/loc_platform.cpp

PHASE3_SRCS := $(TEST_DIR)/test_phase3.cpp $(PHASE_CORE) $(TEST_UTIL)
PHASE4_SRCS := $(TEST_DIR)/test_phase4.cpp $(PHASE_CORE) $(TEST_UTIL)
PHASE5_SRCS := $(TEST_DIR)/test_phase5.cpp $(PHASE_CORE) $(TEST_UTIL)
PHASE6_SRCS := $(TEST_DIR)/test_phase6.cpp $(PHASE_CORE) $(TEST_UTIL)
RACE_SRCS   := $(TEST_DIR)/loc_service_race_tester.cpp $(PHASE_CORE) $(TEST_UTIL)

PREFIX ?= /usr/local/bin

# ---------------------------------------------------------------------------
# Default target
# ---------------------------------------------------------------------------
.PHONY: default
default: loc loc_service

# ---------------------------------------------------------------------------
# Main binaries
# ---------------------------------------------------------------------------
loc: $(LOC_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

loc_service: $(SVC_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

# ---------------------------------------------------------------------------
# Pattern rules
# ---------------------------------------------------------------------------
%.o: %.cpp
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -Iinclude -I$(SHARED_DIR) -c $< -o $@

$(SHARED_DIR)/%.o: $(SHARED_DIR)/%.c
	$(CC) $(CFLAGS) -Iinclude -I$(SHARED_DIR) -c $< -o $@

$(TEST_OBJDIR)/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -c $< -o $@

# ---------------------------------------------------------------------------
# Test executables
# ---------------------------------------------------------------------------
.PHONY: test executables

$(TEST_DIR)/test_phase1: $(PHASE1_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/test_phase2: $(PHASE2_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/test_phase3: $(PHASE3_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/test_phase4: $(PHASE4_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/test_phase5: $(PHASE5_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/test_phase6: $(PHASE6_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

$(TEST_DIR)/loc_service_race_tester: $(RACE_SRCS)
	$(CXX) $(CXXFLAGS) -Iinclude -I$(SHARED_DIR) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $@"

# ---------------------------------------------------------------------------
# Test runner
# ---------------------------------------------------------------------------
.PHONY: test
test: loc loc_service $(TEST_DIR)/test_phase1 $(TEST_DIR)/test_phase2 \
      $(TEST_DIR)/test_phase3 $(TEST_DIR)/test_phase4 \
      $(TEST_DIR)/test_phase5 $(TEST_DIR)/test_phase6 \
      $(TEST_DIR)/loc_service_race_tester
	@echo ""
	@echo "=== Running all test phases ==="
	@echo ""
	@total=0; passed=0; failed=0; \
	for phase in test_phase1 test_phase2 test_phase3 test_phase4 test_phase5 test_phase6; do \
	    echo "--- Running $$phase ---"; \
	    if [ -x "$(TEST_DIR)/$$phase" ]; then \
	        "$(TEST_DIR)/$$phase"; \
	        rc=$$?; \
	        if [ $$rc -eq 0 ]; then \
	            echo "$$phase: PASS"; \
	            passed=$$((passed + 1)); \
	        else \
	            echo "$$phase: FAIL (exit code $$rc)"; \
	            failed=$$((failed + 1)); \
	        fi; \
	    else \
	        echo "$$phase: NOT FOUND"; \
	        failed=$$((failed + 1)); \
	    fi; \
	    echo ""; \
	    total=$$((total + 1)); \
	done; \
	echo "=== Results: $$passed passed, $$failed failed ==="; \
	[ $$failed -eq 0 ]

# ---------------------------------------------------------------------------
# ThreadSanitizer build
# ---------------------------------------------------------------------------
.PHONY: tsan
tsan: CXXFLAGS = -std=c++17 -Wall -Wextra -O1 -g -fsanitize=thread -pthread
tsan: LDFLAGS = -fsanitize=thread -pthread
tsan: CFLAGS = -O1 -g -fsanitize=thread
tsan: clean-obj loc loc_service $(TEST_DIR)/loc_service_race_tester
	@echo ""
	@echo "=== TSAN build complete ==="

# ---------------------------------------------------------------------------
# Clean
# ---------------------------------------------------------------------------
.PHONY: clean
clean:
	rm -f loc loc_service
	rm -f $(SRC_DIR)/*.o $(SHARED_DIR)/*.o
	rm -f $(TEST_DIR)/test_phase1 $(TEST_DIR)/test_phase2
	rm -f $(TEST_DIR)/test_phase3 $(TEST_DIR)/test_phase4
	rm -f $(TEST_DIR)/test_phase5 $(TEST_DIR)/test_phase6
	rm -f $(TEST_DIR)/loc_service_race_tester
	rm -rf $(TEST_OBJDIR)
	@echo "Clean complete."

.PHONY: clean-obj
clean-obj:
	rm -f $(SRC_DIR)/*.o $(SHARED_DIR)/*.o

# ---------------------------------------------------------------------------
# Install / Uninstall
# ---------------------------------------------------------------------------
.PHONY: install
install: loc loc_service
	install -d $(DESTDIR)$(PREFIX)
	install -m 755 loc $(DESTDIR)$(PREFIX)/loc
	install -m 755 loc_service $(DESTDIR)$(PREFIX)/loc_service
	@echo "Installed to $(DESTDIR)$(PREFIX): loc, loc_service"

.PHONY: uninstall
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/loc $(DESTDIR)$(PREFIX)/loc_service
	@echo "Removed from $(DESTDIR)$(PREFIX): loc, loc_service"

# ---------------------------------------------------------------------------
# Help
# ---------------------------------------------------------------------------
.PHONY: help
help:
	@echo "LOC Build System (WSL/Linux)"
	@echo ""
	@echo "Targets:"
	@echo "  default      Build loc and loc_service"
	@echo "  loc          Build main LOC binary"
	@echo "  loc_service  Build service binary"
	@echo "  test         Build everything and run all test phases"
	@echo "  clean        Remove all build artifacts"
	@echo "  tsan         Rebuild with ThreadSanitizer enabled"
	@echo "  install      Install binaries to PREFIX ($(PREFIX))"
	@echo "  uninstall    Remove installed binaries"
	@echo ""
	@echo "Variables:"
	@echo "  CXX          C++ compiler (default: $(CXX))"
	@echo "  CXXFLAGS     Compiler flags (default: $(CXXFLAGS))"
	@echo "  PREFIX       Install prefix (default: $(PREFIX))"
	@echo "  DESTDIR      Staging root for install (default: empty)"
