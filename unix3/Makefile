CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pedantic
LDLIBS   := -lcrypto

.PHONY: all test clean

all: dedup

dedup: dedup.cpp
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDLIBS)

test: dedup
	sh test.sh

clean:
	rm -rf dedup testdir
