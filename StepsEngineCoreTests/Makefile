CXX ?= clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -g

BUILD_DIR := build
RUNNER := $(BUILD_DIR)/steps_engine_core_tests
SRCS := $(wildcard *.cpp)
HDRS := $(wildcard *.hpp) $(wildcard ../StepsEngineCore/*.hpp)

.PHONY: test clean

test: $(RUNNER)
	./$(RUNNER)

$(RUNNER): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

clean:
	rm -rf $(BUILD_DIR)
