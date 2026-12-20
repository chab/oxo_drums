CXX ?= clang++
CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -Wno-unused-parameter -O2 -I../../third_party/nlohmann_json/include \
            -I../../OxoDrumsAudioUnit/Parameters

BUILD_DIR := build
BIN := $(BUILD_DIR)/geist_import
HDRS := $(wildcard *.hpp) $(wildcard ../../DrumsCore/*.hpp) $(wildcard ../../EngineCore/*.hpp) \
        $(wildcard ../../StepsEngineCore/*.hpp) $(wildcard ../../OxoDrumsAudioUnit/DSP/*.hpp)

.PHONY: all clean

all: $(BIN)

$(BIN): main.cpp $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) main.cpp -o $@

clean:
	rm -rf $(BUILD_DIR)
