.PHONY: build loader runtime rust test install deb verify clean

build: loader runtime rust

loader:
	cmake -S loader -B loader/build -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build loader/build

runtime:
	cmake -S runtime -B runtime/build -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build runtime/build -j $$(nproc)

rust:
	cargo build --release

test: loader
	cc -std=c11 -O2 -Wall -Wextra -Werror -Iinclude loader/tests/test_loader.c loader/src/webvex_loader.c -ldl -lpthread -o /tmp/test_loader
	/tmp/test_loader
	cargo test

install:
	bash ./scripts/install-webvex.sh

deb:
	bash ./packaging/build-deb.sh

verify:
	bash ./scripts/run-integration-tests.sh

clean:
	rm -rf loader/build runtime/build target dist /tmp/test_loader
