CXX ?= clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -g -I../third_party/nlohmann_json/include
CXXFLAGS20 ?= -std=c++20 -Wall -Wextra -Werror -Wno-unused-parameter -O1 -g -I.. -I../third_party/nlohmann_json/include -I../OxoDrumsAudioUnit/Parameters

BUILD_DIR := build
RUNNER := $(BUILD_DIR)/drums_core_tests
ENGINE_RUNNER := $(BUILD_DIR)/multi_pad_edit_tests
SRCS := $(filter-out MultiPadEditTests.cpp,$(wildcard *.cpp))
HDRS := $(wildcard *.hpp) $(wildcard ../DrumsCore/*.hpp) $(wildcard ../EngineCore/*.hpp) \
        $(wildcard ../StepsEngineCore/*.hpp) $(wildcard ../StepsDocumentCore/*.hpp)
ENGINE_HDRS := $(HDRS) $(wildcard ../OxoDrumsAudioUnit/DSP/*.hpp) $(wildcard ../OxoDrumsAudioUnit/DSP/*.h)

.PHONY: test clean

test: $(RUNNER) $(ENGINE_RUNNER)
	./$(RUNNER)
	./$(ENGINE_RUNNER)

$(RUNNER): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

$(ENGINE_RUNNER): MultiPadEditTests.cpp main.cpp $(ENGINE_HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS20) MultiPadEditTests.cpp main.cpp -o $@

clean:
	rm -rf $(BUILD_DIR)
