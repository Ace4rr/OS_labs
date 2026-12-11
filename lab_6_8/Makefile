CXX = clang++
CXXFLAGS = -Wall -Wextra -Werror -O2 -std=c++17 -pthread

ZMQ_PREFIX := $(shell brew --prefix zeromq 2>/dev/null)
ifneq ($(ZMQ_PREFIX),)
	CXXFLAGS += -I$(ZMQ_PREFIX)/include
	LDFLAGS += -L$(ZMQ_PREFIX)/lib
endif
LDFLAGS += -lzmq

.PHONY: all clean

all: controller worker

controller: controller.cpp bst.h common.h
	$(CXX) $(CXXFLAGS) -o $@ controller.cpp $(LDFLAGS)

worker: worker.cpp common.h
	$(CXX) $(CXXFLAGS) -o $@ worker.cpp $(LDFLAGS)

clean:
	rm -f controller worker
