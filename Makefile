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

test: $(BIN)
	bash scripts/test.sh ./$(BIN)

clean:
	rm -rf $(BUILD) $(BIN)

.PHONY: test clean
