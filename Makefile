PLUGIN_NAME := three_synth
PLUGIN_SOURCES := src/three_synth.cpp src/voice_controller.cpp src/fx_rack.cpp \
	src/vector_voice.cpp src/strata_voice.cpp src/halyard_voice.cpp

UNAME_S := $(shell uname -s)
TARGET ?= hardware
PYTHON ?= python3

ARM_CXX ?= arm-none-eabi-g++
ARM_NM ?= arm-none-eabi-nm
ARM_READELF ?= arm-none-eabi-readelf
ARM_SIZE ?= arm-none-eabi-size
ifeq ($(UNAME_S),Darwin)
NATIVE_CXX ?= clang++
else
NATIVE_CXX ?= g++
endif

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
PACKAGE_ZIP := build/$(PLUGIN_NAME).zip
OBJECTS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(PLUGIN_SOURCES))
DEPS := $(OBJECTS:.o=.d)

CORE_DSP_TEST := build/unit/core_dsp_test
VECTOR_STRATA_TEST := build/unit/vector_strata_test
HALYARD_TEST := build/unit/halyard_voice_test
PLUGIN_TEST := build/unit/plugin_integration_test
PRESET_LOADER_TEST := build/unit/preset_loader_test
UNIT_TESTS := $(CORE_DSP_TEST) $(VECTOR_STRATA_TEST) $(HALYARD_TEST) $(PLUGIN_TEST) $(PRESET_LOADER_TEST)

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

$(CORE_DSP_TEST): tests/core_dsp_test.cpp src/dsp_common.h src/voice_controller.h src/voice_controller.cpp src/fx_rack.h src/fx_rack.cpp
	@mkdir -p $(@D)
	$(NATIVE_CXX) -std=c++11 -O1 -g $(COMMON_WARNINGS) -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer -Isrc \
		tests/core_dsp_test.cpp src/voice_controller.cpp src/fx_rack.cpp -o $@

$(VECTOR_STRATA_TEST): tests/vector_strata_test.cpp src/dsp_common.h src/voice_controller.h src/vector_voice.h src/vector_voice.cpp src/strata_voice.h src/strata_voice.cpp
	@mkdir -p $(@D)
	$(NATIVE_CXX) -std=c++11 -O1 -g $(COMMON_WARNINGS) -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer -Isrc \
		tests/vector_strata_test.cpp src/vector_voice.cpp src/strata_voice.cpp -o $@

$(HALYARD_TEST): tests/halyard_voice_test.cpp src/dsp_common.h src/voice_controller.h src/halyard_voice.h src/halyard_voice.cpp
	@mkdir -p $(@D)
	$(NATIVE_CXX) -std=c++11 -O1 -g $(COMMON_WARNINGS) -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer -Isrc \
		tests/halyard_voice_test.cpp src/halyard_voice.cpp -o $@

$(PLUGIN_TEST): tests/plugin_integration_test.cpp tests/mock_nt_globals.cpp $(PLUGIN_SOURCES) src/params.h src/dsp_common.h src/voice_controller.h src/fx_rack.h src/vector_voice.h src/strata_voice.h src/halyard_voice.h
	@mkdir -p $(@D)
	$(NATIVE_CXX) -std=c++11 -O1 -g $(COMMON_WARNINGS) -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer $(INCLUDES) \
		tests/plugin_integration_test.cpp tests/mock_nt_globals.cpp $(PLUGIN_SOURCES) -o $@

$(PRESET_LOADER_TEST): tests/preset_loader_test.cpp tests/mock_nt_globals.cpp $(PLUGIN_SOURCES) src/params.h
	@mkdir -p $(@D)
	$(NATIVE_CXX) -std=c++11 -O1 -g $(COMMON_WARNINGS) -fsanitize=address,undefined \
		-fno-sanitize-recover=all -fno-omit-frame-pointer $(INCLUDES) \
		tests/preset_loader_test.cpp tests/mock_nt_globals.cpp $(PLUGIN_SOURCES) -o $@

unit: $(UNIT_TESTS)
	ASAN_OPTIONS=detect_leaks=0 $(CORE_DSP_TEST)
	ASAN_OPTIONS=detect_leaks=0 $(VECTOR_STRATA_TEST)
	ASAN_OPTIONS=detect_leaks=0 $(HALYARD_TEST)
	ASAN_OPTIONS=detect_leaks=0 $(PLUGIN_TEST)
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) -m unittest discover -s tests -p 'test_*.py' -v

presets:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) scripts/generate_presets.py --starter --out-dir presets

package: hardware
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) scripts/package_release.py \
		--plugin plugins/$(PLUGIN_NAME).o \
		--presets-dir presets \
		--output $(PACKAGE_ZIP)

inspect: hardware
	$(PYTHON) scripts/inspect_elf.py $(ARM_READELF) $(ARM_NM) plugins/$(PLUGIN_NAME).o

size: hardware
	$(ARM_SIZE) -A plugins/$(PLUGIN_NAME).o
	$(ARM_NM) -S --size-sort -C plugins/$(PLUGIN_NAME).o | tail -n 25

static-analysis:
	cppcheck --enable=warning,style,performance,portability --std=c++11 \
		--error-exitcode=1 --suppress=missingIncludeSystem \
		-Isrc -I./distingNT_API/include $(PLUGIN_SOURCES)

ci: clean unit hardware inspect test static-analysis size

clean:
	rm -rf build plugins

-include $(DEPS)

.PHONY: all hardware test unit presets package inspect size static-analysis ci clean
