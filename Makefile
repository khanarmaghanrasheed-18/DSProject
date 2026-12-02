# PaperTrail - CS2001 Data Structures, Fall 2026
CXX ?= g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2
SRC = src/main.cpp src/tracker.cpp src/bptree.cpp src/engine_core.cpp \
      src/engine_cmds.cpp src/engine_merge.cpp src/engine_tools.cpp
HDR = src/ds.h src/avl.h src/bloom.h src/bptree.h src/graph.h src/engine.h src/tracker.h

papertrail: $(SRC) $(HDR)
	$(CXX) $(CXXFLAGS) $(SRC) -o papertrail

# unit tests of the hand-written foundations
unit: tests/unit_tests.cpp src/bptree.cpp $(HDR)
	$(CXX) $(CXXFLAGS) tests/unit_tests.cpp src/bptree.cpp -o unit_tests

clean:
	rm -f papertrail papertrail.exe unit_tests unit_tests.exe fuzz_*.txt
