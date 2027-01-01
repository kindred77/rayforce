CFLAGS ?= -O3 -march=native
FLAGS = -std=c17 -Wall -Wextra -Werror -pthread -fopenmp-simd $(CFLAGS)
SRC = pool.c operators.c
all: libvk.a
%.o: %.c vk.h
	$(CC) $(FLAGS) -c $< -o $@
libvk.a: $(SRC:.c=.o)
	$(AR) rcs $@ $^
test: libvk.a test.c
	$(CC) $(FLAGS) test.c libvk.a -o vk-test
	./vk-test
.PHONY: all test

vk-query: libvk.a bench/query.c bench/olap.h bench/common.h
	$(CC) $(FLAGS) -Wno-unused-function -Wno-unused-variable bench/query.c libvk.a -o $@
