# Host tests for hearing-guard's sample processing (no QNX SDK needed).
#   make            build and run (with sanitizers if the compiler has them)
CC ?= cc
SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS ?= -std=gnu11 -O1 -g -Wall -Wextra -Werror
SAMPLES ?= 1000000

all: test

test_guard_dsp: test_guard_dsp.c ../guard_dsp.h ../guard_watch.h
	$(CC) $(CFLAGS) $(SAN) -o $@ test_guard_dsp.c -lm

test: test_guard_dsp
	./test_guard_dsp $(SAMPLES)

clean:
	rm -f test_guard_dsp *.exe

.PHONY: all test clean
