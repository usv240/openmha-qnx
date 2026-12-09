# Host tests for the /dev/mha policy (no QNX SDK needed).
#   make            build and run the table and property tests (with sanitizers if the compiler has them)
#   make fuzz       libFuzzer target (clang), runs for FUZZ_SECONDS
CC ?= cc
SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
CFLAGS ?= -std=gnu11 -O1 -g -Wall -Wextra -Werror
FUZZ_SECONDS ?= 60
ITERATIONS ?= 300000

all: test

test_policy: test_policy.c ../policy.c ../policy.h
	$(CC) $(CFLAGS) $(SAN) -o $@ test_policy.c ../policy.c -lm

test: test_policy
	./test_policy $(ITERATIONS)

fuzz_policy: fuzz_policy.c ../policy.c ../policy.h
	clang $(CFLAGS) -Wno-unused-function -fsanitize=fuzzer,address,undefined -o $@ fuzz_policy.c ../policy.c

fuzz: fuzz_policy
	mkdir -p corpus && ./fuzz_policy -max_total_time=$(FUZZ_SECONDS) -max_len=512 corpus

clean:
	rm -rf test_policy fuzz_policy corpus *.exe

.PHONY: all test fuzz clean
