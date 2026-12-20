# Render CPU bench (main.cpp). `make` = the shipping flags (-O2, IEEE math);
# `make compare` also builds and runs what the products got before
# 2026-11-21: -Os (iPad Release, Xcode's default) and -O1 + the VST3 SDK's
# -ffast-math -ffp-contract=fast (mac VST3 / AUv2). ARGS = bench arguments.
CXX ?= clang++
ROOT := $(abspath ../..)
BUILD_DIR := build
COMMON := -std=c++20 -DNDEBUG -DRELEASE=1 -I$(ROOT)/OxoDrumsAudioUnit/Parameters -I$(ROOT)/third_party/nlohmann_json/include -DOXO_BENCH_ROOT='"$(ROOT)"'
HDRS := $(wildcard $(ROOT)/DrumsCore/*.hpp) $(wildcard $(ROOT)/EngineCore/*.hpp) \
        $(wildcard $(ROOT)/StepsEngineCore/*.hpp) $(wildcard $(ROOT)/OxoDrumsAudioUnit/DSP/*.hpp)
ARGS ?=

.PHONY: run compare clean

run: $(BUILD_DIR)/bench_O2
	./$(BUILD_DIR)/bench_O2 $(ARGS)

compare: $(BUILD_DIR)/bench_O2 $(BUILD_DIR)/bench_Os $(BUILD_DIR)/bench_O1_fastmath
	./$(BUILD_DIR)/bench_O2 $(ARGS)
	./$(BUILD_DIR)/bench_Os $(ARGS)
	./$(BUILD_DIR)/bench_O1_fastmath $(ARGS)

$(BUILD_DIR)/bench_O2: main.cpp $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(COMMON) -O2 -DOXO_BENCH_FLAGS='"-O2"' main.cpp -o $@

$(BUILD_DIR)/bench_Os: main.cpp $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(COMMON) -Os -DOXO_BENCH_FLAGS='"-Os"' main.cpp -o $@

$(BUILD_DIR)/bench_O1_fastmath: main.cpp $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(COMMON) -O1 -ffast-math -ffp-contract=fast -DOXO_BENCH_FLAGS='"-O1 -ffast-math"' main.cpp -o $@

clean:
	rm -rf $(BUILD_DIR)
