CXX ?= clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -g -I../third_party/nlohmann_json/include

BUILD_DIR := build
RUNNER := $(BUILD_DIR)/geist_import_tests
SRCS := $(wildcard *.cpp)
HDRS := $(wildcard *.hpp) $(wildcard ../DrumsCore/*.hpp) $(wildcard ../EngineCore/*.hpp) \
        $(wildcard ../StepsEngineCore/*.hpp) $(wildcard ../StepsDocumentCore/*.hpp)

.PHONY: test clean

test: $(RUNNER)
	./$(RUNNER)

$(RUNNER): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

clean:
	rm -rf $(BUILD_DIR)
