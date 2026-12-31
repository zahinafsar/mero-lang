LLVM := /opt/homebrew/opt/llvm@22
CXX := /usr/bin/clang++
CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -Wno-trigraphs -isystem $(LLVM)/include
LDFLAGS := -L$(LLVM)/lib -lLLVM-22 -Wl,-rpath,$(LLVM)/lib
ZSTD := /opt/homebrew/opt/zstd
OPENSSL := /opt/homebrew/opt/openssl@3
RUNTIME_FLAGS := -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-rtti -mmacosx-version-min=13.3

TRUST_VERSION := $(shell cat VERSION)

ifeq ($(TRUST_VERSION),)
$(error VERSION is missing or empty)
endif

ifdef STATIC
LLVM_LIBRARIES := $(shell $(LLVM)/bin/llvm-config --link-static --libs --system-libs passes aarch64)
LDFLAGS := -L$(LLVM)/lib $(filter-out -lzstd,$(LLVM_LIBRARIES)) $(ZSTD)/lib/libzstd.a -Wl,-dead_strip
endif

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(SOURCES:src/%.cpp=build/%.o)
RUNTIME_SOURCES := $(wildcard runtime/*.cpp)
RUNTIME_OBJECTS := $(RUNTIME_SOURCES:runtime/%.cpp=build/runtime/%.o)
SECURE_SOURCES := $(wildcard runtime/secure/*.cpp)
SECURE_OBJECTS := $(SECURE_SOURCES:runtime/%.cpp=build/runtime/%.o)
SECURE_FILES := build/secure.o build/libssl.a build/libcrypto.a

.PHONY: all clean test

all: build/trust build/runtime.o $(SECURE_FILES)

build/trust: $(OBJECTS) build/runtime/pattern.o
	$(CXX) $^ $(LDFLAGS) -o $@

build/library.inc: library/embed.sh $(wildcard library/*.ts) | build
	library/embed.sh > $@.tmp
	mv $@.tmp $@

build/library.o: build/library.inc
build/library.o: CXXFLAGS += -Ibuild

build/main.o: VERSION
build/main.o: CXXFLAGS += -DTRUST_VERSION='"$(TRUST_VERSION)"'

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

build/runtime.o: $(RUNTIME_OBJECTS)
	/usr/bin/ld -r $^ -o $@

build/secure.o: $(SECURE_OBJECTS)
	/usr/bin/ld -r $^ -o $@

build/lib%.a: $(OPENSSL)/lib/lib%.a | build
	install -m 644 $< $@

build/runtime/secure/%.o: RUNTIME_FLAGS += -isystem $(OPENSSL)/include

build/runtime/%.o: runtime/%.cpp | build
	mkdir -p $(@D)
	$(CXX) $(RUNTIME_FLAGS) -MMD -MP -c $< -o $@

build:
	mkdir -p build

clean:
	rm -rf build

test: all
	/usr/bin/python3 test/run.py $(FILTER)

-include $(OBJECTS:.o=.d) $(RUNTIME_OBJECTS:.o=.d) $(SECURE_OBJECTS:.o=.d)
