CXXFLAGS ?= -O2 -Wall -Wextra

latex2png: latex2png.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 $< $(LDFLAGS) -lpng $(LDLIBS) -o $@

.PHONY: test clean
test: latex2png
	python3 test.py

clean:
	$(RM) latex2png
