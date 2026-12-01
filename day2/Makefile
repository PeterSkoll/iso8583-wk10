CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -pthread
TARGET = gateway

.PHONY: all clean test

all: $(TARGET)

$(TARGET): gateway.cpp logger.hpp
	$(CXX) $(CXXFLAGS) gateway.cpp -o $(TARGET)

clean:
	rm -f $(TARGET)

test: $(TARGET)
	python3 public/test_gateway.py --gateway-cmd './gateway {listen} {authorizer}'
