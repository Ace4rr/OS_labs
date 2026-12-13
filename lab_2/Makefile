CC ?= cc
CFLAGS = -Wall -Wextra -O2 -std=c11 -D_POSIX_C_SOURCE=200809L

TARGETS = parent child

.PHONY: all clean

all: $(TARGETS)

parent: parent.c
	$(CC) $(CFLAGS) -o $@ $<

child: child.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(TARGETS)
