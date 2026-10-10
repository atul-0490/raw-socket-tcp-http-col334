# Run `make` in the top-level directory. Binaries go to build/.

CXX := g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
BUILD := build

COMMON := checksum ip rawsock tcp_segment tcp_conn pktlog
COMMON_OBJS := $(COMMON:%=$(BUILD)/%.o)
HEADERS := $(wildcard src/*.h)

all: $(BUILD)/http_client $(BUILD)/http_server

$(BUILD)/http_client: $(BUILD)/http_client.o $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(BUILD)/http_server: $(BUILD)/http_server.o $(COMMON_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(BUILD)/%.o: src/%.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

test: $(BUILD)/test_checksum
	./$(BUILD)/test_checksum

$(BUILD)/test_checksum: tests/test_checksum.cpp $(BUILD)/checksum.o $(BUILD)/ip.o $(BUILD)/tcp_segment.o
	$(CXX) $(CXXFLAGS) -o $@ $^

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
