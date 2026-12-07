SRC_DIR := ../SpacePiMITM/src
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined

SOURCES := test_bridge.cpp \
           $(SRC_DIR)/proto/FrameParser.cpp \
           $(SRC_DIR)/bridge/Bridge.cpp

RFID_SOURCES := test_rfid.cpp \
                $(SRC_DIR)/rfid/SpoolTag.cpp

.PHONY: test rfid clean
test: test_bridge test_rfid
	./test_bridge
	./test_rfid

rfid: test_rfid
	./test_rfid

test_bridge: $(SOURCES) $(wildcard $(SRC_DIR)/*/*.h)
	$(CXX) $(CXXFLAGS) -o $@ $(SOURCES)

test_rfid: $(RFID_SOURCES) $(wildcard $(SRC_DIR)/rfid/*.h)
	$(CXX) $(CXXFLAGS) -o $@ $(RFID_SOURCES)

clean:
	rm -f test_bridge test_rfid
