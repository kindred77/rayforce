CFLAGS ?= -O3 -march=native
FLAGS = -std=c17 -Wall -Wextra -Werror -pthread -fopenmp-simd $(CFLAGS)
SRC = pool.c operators.c vector.c pipeline.c hash.c
all: libvk.a
%.o: %.c vk.h internal.h
	$(CC) $(FLAGS) -c $< -o $@
libvk.a: $(SRC:.c=.o)
	$(AR) rcs $@ $^
test: libvk.a test.c
	$(CC) $(FLAGS) test.c libvk.a -o vk-test
	./vk-test
	$(CC) $(FLAGS) generic_test.c libvk.a -o vk-generic
	./vk-generic
.PHONY: all test

vk-query: libvk.a bench/query.c bench/olap.h bench/common.h
	$(CC) $(FLAGS) -Wno-unused-function -Wno-unused-variable bench/query.c libvk.a -o $@

sanitizers: $(SRC) test.c vk.h internal.h
	$(CC) $(FLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(SRC) test.c -o vk-sanitize
	./vk-sanitize
	$(CC) $(FLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(SRC) generic_test.c -o vk-generic-san
	./vk-generic-san
.PHONY: sanitizers
