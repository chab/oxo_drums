# flac_tool (see flac_tool.cpp).
CXX ?= clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O2

BUILD_DIR := build
TOOL := $(BUILD_DIR)/flac_tool
HDRS := $(wildcard ../../DrumsCore/*.hpp) $(wildcard ../../EngineCore/*.hpp)

.PHONY: all clean
all: $(TOOL)

$(TOOL): flac_tool.cpp $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -I../../third_party/nlohmann_json/include flac_tool.cpp -o $@

clean:
	rm -rf $(BUILD_DIR)
