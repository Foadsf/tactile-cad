CXX ?= g++
CC  ?= gcc
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Werror -Wpedantic -Icore/include
CFLAGS   := -std=c99 -O2 -Wall -Wextra -Werror -Wpedantic -Icore/include
UBSAN    := -fsanitize=undefined -fno-sanitize-recover=all -D_GLIBCXX_DEBUG

.PHONY: all clean test test-ubsan rust verify

all: build/libtactile_cad.a build/tcad-cli build/test_canonical build/test_layout_matrix build/test_mvp build/test_c99_consumer

build:
	mkdir -p build

build/libtactile_cad.a: core/src/c_api.cpp core/include/tactile_cad.h core/include/tcad/*.hpp | build
	$(CXX) $(CXXFLAGS) -c core/src/c_api.cpp -o build/c_api.o
	ar rcs $@ build/c_api.o

build/tcad-cli: core/src/tcad_cli.cpp build/libtactile_cad.a
	$(CXX) $(CXXFLAGS) core/src/tcad_cli.cpp build/libtactile_cad.a -o $@

build/test_canonical: core/tests/test_canonical.cpp build/libtactile_cad.a
	$(CXX) $(CXXFLAGS) core/tests/test_canonical.cpp build/libtactile_cad.a -o $@

build/test_layout_matrix: core/tests/test_layout_matrix.cpp build/libtactile_cad.a
	$(CXX) $(CXXFLAGS) core/tests/test_layout_matrix.cpp build/libtactile_cad.a -o $@

build/test_mvp: core/tests/test_mvp.cpp build/libtactile_cad.a
	$(CXX) $(CXXFLAGS) core/tests/test_mvp.cpp build/libtactile_cad.a -o $@

build/test_c99_consumer: core/tests/test_c99_consumer.c build/libtactile_cad.a
	$(CC) $(CFLAGS) core/tests/test_c99_consumer.c build/libtactile_cad.a -lstdc++ -lm -o $@

test: all
	./build/test_canonical
	./build/test_layout_matrix
	./build/test_mvp
	./build/test_c99_consumer

test-ubsan: | build
	$(CXX) $(CXXFLAGS) $(UBSAN) -c core/src/c_api.cpp -o build/c_api_u.o
	ar rcs build/libtactile_cad_u.a build/c_api_u.o
	$(CXX) $(CXXFLAGS) $(UBSAN) core/tests/test_canonical.cpp build/libtactile_cad_u.a -o build/test_canonical_u
	$(CXX) $(CXXFLAGS) $(UBSAN) core/tests/test_layout_matrix.cpp build/libtactile_cad_u.a -o build/test_layout_matrix_u
	$(CXX) $(CXXFLAGS) $(UBSAN) core/tests/test_mvp.cpp build/libtactile_cad_u.a -o build/test_mvp_u
	$(CC) $(CFLAGS) -fsanitize=undefined -fno-sanitize-recover=all core/tests/test_c99_consumer.c build/libtactile_cad_u.a -lstdc++ -lm -o build/test_c99_u
	./build/test_canonical_u
	./build/test_layout_matrix_u
	./build/test_mvp_u
	./build/test_c99_u

rust:
	cd rust && cargo test --workspace --offline

verify:
	python3 scripts/verify_all.py

clean:
	rm -rf build rust/target
