CXX      ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Wpedantic
LDFLAGS  ?=
BUILD    := build
BIN      := mygit

SRCS := $(wildcard src/*.cpp)
OBJS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(SRCS))
HDRS := $(wildcard include/*.hpp)

$(BIN): $(OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/%.o: src/%.cpp $(HDRS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -I include -c $< -o $@

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/diff_hunks: tests/diff_hunks.cpp $(BUILD)/Diff.o include/Diff.hpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -I include $< $(BUILD)/Diff.o $(LDFLAGS) -o $@

test: $(BIN) $(BUILD)/diff_hunks
	./$(BUILD)/diff_hunks
	bash scripts/test.sh ./$(BIN)

clean:
	rm -rf $(BUILD) $(BIN)

.PHONY: test clean
