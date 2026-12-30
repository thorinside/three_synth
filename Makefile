PLUGIN_NAME := three_synth
PLUGIN_SOURCES := src/three_synth.cpp

UNAME_S := $(shell uname -s)
TARGET ?= hardware
PYTHON ?= python3

ARM_CXX ?= arm-none-eabi-g++
ARM_NM ?= arm-none-eabi-nm
ARM_READELF ?= arm-none-eabi-readelf
ARM_SIZE ?= arm-none-eabi-size
NATIVE_CXX ?= clang++

COMMON_WARNINGS := -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Werror
COMMON_FLAGS := -std=c++11 -fPIC -ffunction-sections -fdata-sections \
	-fno-rtti -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
	$(COMMON_WARNINGS)
INCLUDES := -Isrc -I./distingNT_API/include

ifeq ($(TARGET),hardware)
CXX := $(ARM_CXX)
CXXFLAGS := $(COMMON_FLAGS) -mcpu=cortex-m7 -mfpu=fpv5-d16 -mfloat-abi=hard -mthumb -Os
LDFLAGS := -Wl,--relocatable -nostdlib
EXT := o
BUILD_DIR := build/hardware
else ifeq ($(TARGET),test)
CXX := $(NATIVE_CXX)
CXXFLAGS := $(COMMON_FLAGS) -Os
ifeq ($(UNAME_S),Darwin)
LDFLAGS := -dynamiclib -undefined dynamic_lookup
EXT := dylib
else
LDFLAGS := -shared
EXT := so
endif
BUILD_DIR := build/test
else
$(error Unknown TARGET '$(TARGET)'; expected hardware or test)
endif

OUTPUT := plugins/$(PLUGIN_NAME).$(EXT)
OBJECTS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(PLUGIN_SOURCES))
DEPS := $(OBJECTS:.o=.d)

all: $(OUTPUT)

$(OUTPUT): $(OBJECTS)
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -MMD -MP -c -o $@ $<

hardware:
	@$(MAKE) TARGET=hardware all

test:
	@$(MAKE) TARGET=test all

inspect: hardware
	$(PYTHON) scripts/inspect_elf.py $(ARM_READELF) $(ARM_NM) plugins/$(PLUGIN_NAME).o

size: hardware
	$(ARM_SIZE) -A plugins/$(PLUGIN_NAME).o
	$(ARM_NM) -S --size-sort -C plugins/$(PLUGIN_NAME).o | tail -n 25

static-analysis:
	cppcheck --enable=warning,style,performance,portability --std=c++11 \
		--error-exitcode=1 --suppress=missingIncludeSystem \
		-Isrc -I./distingNT_API/include $(PLUGIN_SOURCES)

clean:
	rm -rf build plugins

-include $(DEPS)

.PHONY: all hardware test inspect size static-analysis clean
