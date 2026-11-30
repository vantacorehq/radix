CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -Werror -O2

.PHONY: all test clean
all: test

test: radix_test
	./radix_test

radix_test: radix.c test.c radix.h
	$(CC) $(CFLAGS) -o $@ radix.c test.c

clean:
	rm -f radix_test
