CC      = gcc
CFLAGS  = -Wall -g -I./include

SRCS    = src/ip_generator.c src/pdcp.c src/rlc.c src/mac.c \
          src/loopback.c src/stack.c src/main.c

all: build/5g_l2_stack

build:
	mkdir -p build

build/5g_l2_stack: build $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o build/5g_l2_stack -lm

run: build/5g_l2_stack
	./build/5g_l2_stack

test_rlc: build
	$(CC) $(CFLAGS) tests/test_rlc.c src/rlc.c -o build/test_rlc
	./build/test_rlc

clean:
	rm -rf build

report: build/5g_l2_stack
	python3 report/collect_data.py
	python3 report/generate_diagrams.py

report-quick: build/5g_l2_stack
	python3 report/collect_data.py --quick
	python3 report/generate_diagrams.py

.PHONY: all run test_rlc clean report report-quick