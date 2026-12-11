CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
INCLUDES = -Iinclude

SRC = src/order_book.cpp
DEMO = build/demo
TEST = build/test_order_book
BENCH = build/benchmark
SIM = build/market_maker

.PHONY: all test bench sim demo clean

all: $(DEMO) $(TEST) $(BENCH) $(SIM)

$(DEMO): src/main.cpp $(SRC)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) src/main.cpp $(SRC) -o $(DEMO)

$(TEST): tests/test_order_book.cpp $(SRC)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/test_order_book.cpp $(SRC) -o $(TEST)

$(BENCH): bench/benchmark.cpp $(SRC)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) bench/benchmark.cpp $(SRC) -o $(BENCH)

$(SIM): sim/market_maker.cpp $(SRC)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) sim/market_maker.cpp $(SRC) -o $(SIM)

test: $(TEST)
	./$(TEST)

bench: $(BENCH)
	./$(BENCH)

sim: $(SIM)
	./$(SIM)

demo: $(DEMO)
	./$(DEMO)

clean:
	rm -rf build
