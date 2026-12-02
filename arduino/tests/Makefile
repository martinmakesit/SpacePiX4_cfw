SRC_DIR := ../SpacePiMITM/src
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined

SOURCES := test_bridge.cpp \
           $(SRC_DIR)/proto/FrameParser.cpp \
           $(SRC_DIR)/bridge/Bridge.cpp

.PHONY: test clean
test: test_bridge
	./test_bridge

test_bridge: $(SOURCES) $(wildcard $(SRC_DIR)/*/*.h)
	$(CXX) $(CXXFLAGS) -o $@ $(SOURCES)

clean:
	rm -f test_bridge
