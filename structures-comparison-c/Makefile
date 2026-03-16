CC = gcc
CFLAGS = -O3 -std=c99 -Wall -pthread
SRCS = src/main.c src/btree.c src/bptree.c src/lsm.c src/util.c
TARGET = benchmark

# Deteccao de plataforma
UNAME := $(shell uname -s 2>/dev/null || echo Windows)
ifeq ($(UNAME),Linux)
    CFLAGS += -D_GNU_SOURCE
endif

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $^ -lm

clean:
	rm -f $(TARGET)

.PHONY: all clean
