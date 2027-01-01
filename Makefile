SYSTEM := $(shell uname -s)
PROGRAM := build/trust
TRUST_VERSION := $(shell cat VERSION)

ifeq ($(TRUST_VERSION),)
$(error VERSION is missing or empty)
endif

LLD_LIBRARIES := -llldMinGW -llldCOFF -llldELF -llldMachO -llldWasm -llldCommon

ifeq ($(SYSTEM),Darwin)
ifeq ($(shell uname -m),arm64)
BREW := /opt/homebrew/opt
else
BREW := /usr/local/opt
endif
LLVM := $(BREW)/llvm@22
LLD := $(BREW)/lld@22
CXX := /usr/bin/clang++
ZSTD := $(BREW)/zstd
OPENSSL := $(BREW)/openssl@3
STRIP_UNUSED := -Wl,-dead_strip
LDFLAGS := -L$(LLD)/lib $(LLD_LIBRARIES) -L$(LLVM)/lib -lLLVM-22 -Wl,-rpath,$(LLVM)/lib -Wl,-rpath,$(LLD)/lib
else ifeq ($(SYSTEM),Linux)
LLVM := /usr/lib/llvm-22
LLD := $(LLVM)
CXX := $(LLVM)/bin/clang++
STRIP_UNUSED := -static-libstdc++ -static-libgcc -Wl,--gc-sections
LDFLAGS := -L$(LLD)/lib $(LLD_LIBRARIES) -L$(LLVM)/lib -lLLVM-22 -lz -lzstd -Wl,-rpath,$(LLVM)/lib
else
LLVM := /clang64/opt/llvm22
LLD := $(LLVM)
CXX := clang++
STATIC := 1
PROGRAM := build/trust.exe
RESOURCE := build/resource.o
STRIP_UNUSED := -static -fuse-ld=lld -Wl,--gc-sections
endif

CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -Wno-trigraphs -isystem $(LLVM)/include -isystem $(LLD)/include
RUNTIME_FLAGS := -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-rtti -mmacosx-version-min=13.3

ifdef STATIC
LLVM_LIBRARIES := $(shell $(LLVM)/bin/llvm-config --link-static --libs --system-libs)
ifeq ($(LLVM_LIBRARIES),)
$(error $(LLVM)/bin/llvm-config does not list its libraries)
endif
ifeq ($(SYSTEM),Darwin)
LLVM_LIBRARIES := $(filter-out -lzstd,$(LLVM_LIBRARIES)) $(ZSTD)/lib/libzstd.a
else
LLVM_LIBRARIES := $(filter-out -lxml2 %libxml2.dll.a %libz3.so -lz3 -lz -lzstd,$(LLVM_LIBRARIES)) -l:libz.a -l:libzstd.a
EXTRA_OBJECTS := build/xml.o $(RESOURCE)
endif
LDFLAGS := -L$(LLD)/lib $(LLD_LIBRARIES) -L$(LLVM)/lib $(LLVM_LIBRARIES) $(STRIP_UNUSED)
endif

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(SOURCES:src/%.cpp=build/%.o)
RUNTIME_SOURCES := $(wildcard runtime/*.cpp)
RUNTIME_OBJECTS := $(RUNTIME_SOURCES:runtime/%.cpp=build/runtime/%.o)
SECURE_SOURCES := $(wildcard runtime/secure/*.cpp)
SECURE_OBJECTS := $(SECURE_SOURCES:runtime/%.cpp=build/runtime/%.o)
SECURE_FILES := build/secure.o build/libssl.a build/libcrypto.a

.PHONY: all clean test

ifeq ($(SYSTEM),Darwin)
all: $(PROGRAM) build/runtime.o $(SECURE_FILES)
else
all: $(PROGRAM)
endif

$(PROGRAM): $(OBJECTS) build/pattern.o $(EXTRA_OBJECTS)
	$(CXX) $^ $(LDFLAGS) -o $@

build/library.inc: library/embed.sh $(wildcard library/*.tr) | build
	library/embed.sh > $@.tmp
	mv $@.tmp $@

build/library.o: build/library.inc
build/library.o: CXXFLAGS += -Ibuild

build/main.o build/server.o: VERSION
build/main.o build/server.o: CXXFLAGS += -DTRUST_VERSION='"$(TRUST_VERSION)"'

build/resource.o: platforms/trust.rc platforms/trust.manifest | build
	windres platforms/trust.rc -o $@

build/xml.o: platforms/xml.c | build
	$(CXX) -x c -O2 -w -c $< -o $@

build/pattern.o: runtime/pattern.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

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
	/usr/bin/python3 test/server.py
	$(PROGRAM) test examples

-include $(OBJECTS:.o=.d) build/pattern.d $(RUNTIME_OBJECTS:.o=.d) $(SECURE_OBJECTS:.o=.d)
