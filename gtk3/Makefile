CXX ?= g++
CXXFLAGS ?= -O2 -Wall -Wextra

input-visualizer: main.cpp
	$(CXX) -std=c++17 $(CXXFLAGS) $< -o $@ $$(pkg-config --cflags --libs gtk+-3.0)

clean:
	rm -f input-visualizer
