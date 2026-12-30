# DSP tests intentionally work without unpacking the Rack SDK.
RACK_DIR ?= ../Rack-SDK
SOURCES += src/plugin.cpp src/StruckStrings.cpp
DISTRIBUTABLES += res LICENSE.txt README.md docs examples

.DEFAULT_GOAL := all

ifneq ($(filter-out test,$(or $(MAKECMDGOALS),all)),)
include $(RACK_DIR)/plugin.mk

ifdef ARCH_LIN
.PHONY: test-rack
test-rack: build/rack-tests
	LD_LIBRARY_PATH="$(CURDIR):$(abspath $(RACK_DIR))" ./build/rack-tests

build/rack-tests: tests/rack.cpp src/plugin.hpp $(TARGET)
	mkdir -p build
	$(CXX) -iquote src $(CXXFLAGS) $< ./$(TARGET) -L"$(RACK_DIR)" -lRack -o $@
endif
endif

DSP_TEST_FLAGS ?= -std=c++11 -O2 -Wall -Wextra -Wpedantic -Werror

.PHONY: test
test: build/dsp-tests
	./build/dsp-tests

build/dsp-tests: tests/dsp.cpp src/dsp/Engine.hpp Makefile
	mkdir -p build
	$(CXX) $(DSP_TEST_FLAGS) -I src $< -o $@
