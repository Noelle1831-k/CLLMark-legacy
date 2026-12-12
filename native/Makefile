CXXFLAGS ?= -O3 -g -std=c++20 -Wall -Wextra -Wpedantic
CPPFLAGS += -Ibuild/runtime/lib/include
LDLIBS += -lcrypto
LANGS := c cpp javascript python
PARSERS := $(LANGS:%=build/%.parser.o) $(filter-out build/c.scanner.o,$(LANGS:%=build/%.scanner.o)) build/runtime.o
CORE := $(PARSERS) build/codec.o build/binary.o build/carriers.o build/flow.o build/link.o build/trellis.o
.PHONY: all test
all: build/cllmark
build/deps: archives.sha256 fetch.sh
	sh fetch.sh
build/runtime.o: build/deps
	$(CC) $(CPPFLAGS) -O3 -std=gnu11 -Ibuild/runtime/lib/src -c build/runtime/lib/src/lib.c -o $@
build/%.parser.o: build/deps
	$(CC) -O2 -std=gnu11 -Ibuild/$*/src -c build/$*/src/parser.c -o $@
build/%.scanner.o: build/deps
	$(CC) -O2 -std=gnu11 -Ibuild/$*/src -c build/$*/src/scanner.c -o $@
build/audit.o build/flow-audit.o build/short-audit.o: inventory.hpp
build/carriers.o build/flow.o build/link.o: flow.hpp
build/%.o: %.cpp mark.hpp build/deps
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
build/cllmark: build/main.o $(CORE)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
build/audit.o build/sync-audit.o build/flow-audit.o build/short-audit.o build/flow-attack.o: CXXFLAGS += -fopenmp
build/audit: build/audit.o $(CORE)
	$(CXX) $(LDFLAGS) -fopenmp $^ $(LDLIBS) -o $@
build/tests: build/tests.o build/flow-tests.o $(CORE)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
test: build/tests build/cllmark
	build/tests
	bash cli-test.sh
build/readback: build/readback.o $(CORE)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
build/sync-audit: build/sync-audit.o $(CORE)
	$(CXX) $(LDFLAGS) -fopenmp $^ $(LDLIBS) -o $@
build/flow-audit: build/flow-audit.o $(CORE)
	$(CXX) $(LDFLAGS) -fopenmp $^ $(LDLIBS) -o $@
build/short-audit: build/short-audit.o $(CORE)
	$(CXX) $(LDFLAGS) -fopenmp $^ $(LDLIBS) -o $@
build/flow-attack: build/flow-attack.o $(CORE)
	$(CXX) $(LDFLAGS) -fopenmp $^ $(LDLIBS) -o $@
