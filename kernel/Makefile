CFLAGS ?= -O3 -march=native
FLAGS = -std=c17 -Wall -Wextra -Werror -pthread -fopenmp-simd $(CFLAGS)
SRC = pool.c operators.c vector.c pipeline.c hash.c
all: libvk.a
%.o: %.c vk.h internal.h
	$(CC) $(FLAGS) -c $< -o $@
libvk.a: $(SRC:.c=.o)
	$(AR) rcs $@ $^
test: libvk.a test.c generic_test.c
	$(CC) $(FLAGS) test.c libvk.a -o vk-test
	./vk-test
	$(CC) $(FLAGS) generic_test.c libvk.a -o vk-generic
	./vk-generic
.PHONY: all test

vk-query: libvk.a bench/query.c bench/olap.h bench/common.h
	$(CC) $(FLAGS) -Wno-unused-function -Wno-unused-variable bench/query.c libvk.a -o $@

sanitizers: $(SRC) test.c generic_test.c vk.h internal.h
	$(CC) $(FLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(SRC) test.c -o vk-sanitize
	./vk-sanitize
	$(CC) $(FLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(SRC) generic_test.c -o vk-generic-san
	./vk-generic-san
.PHONY: sanitizers

vk-complex: libvk.a bench/complex.c bench/workload.h
	$(CC) $(FLAGS) bench/complex.c libvk.a -o $@

# Optional external benchmark adapter only.
db-complex: bench/complex_db.cpp bench/workload.h
	test -n "$(DUCKDB)"
	$(CXX) -std=c++17 -O3 -DNDEBUG -march=native -I$(DUCKDB)/src/include \
	    -I$(DUCKDB)/third_party/fmt/include $< -L$(DUCKDB)/build/cloud/src \
	    -Wl,-rpath,$(abspath $(DUCKDB))/build/cloud/src -lduckdb -pthread -o $@
