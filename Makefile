CXX = g++
CXXFLAGS = -O2 -std=c++17 -Wall

comets: comets.cpp
	$(CXX) $(CXXFLAGS) -o comets comets.cpp

clean:
	rm -f comets

.PHONY: clean
