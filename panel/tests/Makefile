# Host tests for the panel's hearing-test rule (panel/fit.h; no QNX SDK needed).
#   make            build and run (with sanitizers if the compiler has them)
CC ?= cc
SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS ?= -std=gnu11 -O1 -g -Wall -Wextra -Werror

all: test

test_fit: test_fit.c ../fit.h
	$(CC) $(CFLAGS) $(SAN) -o $@ test_fit.c

test: test_fit
	./test_fit

clean:
	rm -f test_fit *.exe

.PHONY: all test clean
