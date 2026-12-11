CC = clang
CFLAGS = -Wall -Wextra -Werror -O2 -std=c11

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
	EXT = dylib
	SHARED_FLAGS = -dynamiclib -fPIC -install_name @rpath/$@
	RPATH = -Wl,-rpath,.
	DL_LIBS =
else
	EXT = so
	SHARED_FLAGS = -shared -fPIC
	RPATH = -Wl,-rpath,'$$ORIGIN'
	DL_LIBS = -ldl
endif

LIB1 = libimpl1.$(EXT)
LIB2 = libimpl2.$(EXT)

.PHONY: all test clean

all: $(LIB1) $(LIB2) prog1 prog2

$(LIB1): impl1.c contracts.h
	$(CC) $(CFLAGS) $(SHARED_FLAGS) -o $@ impl1.c -lm

$(LIB2): impl2.c contracts.h
	$(CC) $(CFLAGS) $(SHARED_FLAGS) -o $@ impl2.c -lm

prog1: prog1.c contracts.h $(LIB1)
	$(CC) $(CFLAGS) -o $@ prog1.c -L. -limpl1 $(RPATH)

prog2: prog2.c
	$(CC) $(CFLAGS) -o $@ prog2.c $(DL_LIBS)

test: all
	@echo "=== prog1 ==="
	@printf "1 1.5707963 0.001\n2 5 -2 0 5 1 -10\n" | ./prog1
	@echo "=== prog2 ==="
	@printf "1 1.5707963 0.001\n2 5 -2 0 5 1 -10\n0\n1 1.5707963 0.001\n2 5 -2 0 5 1 -10\n" | ./prog2

clean:
	rm -f $(LIB1) $(LIB2) prog1 prog2
