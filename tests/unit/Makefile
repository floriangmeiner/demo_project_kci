# tests/unit/Makefile: host unit tests, built with the PC's gcc and Unity.
#
# Each test_<name>.c here is one test program, linked with app/src/<name>.c
# and Unity. Normally run from the repo root with `make test`. Output goes to
# build/test/ at the repo root.
#
# AddressSanitizer and UndefinedBehaviorSanitizer are on, so an out-of-bounds
# read or a signed overflow fails the test even when the result looks right.
#
# See documentation/build_system.md.

ROOT  := ../..
OUT   := $(ROOT)/build/test
UNITY := $(ROOT)/vendors/throwtheswitch/unity/src
VEC   := $(ROOT)/tests/vectors
GEN   := $(OUT)/gen

ifeq ($(wildcard $(UNITY)/unity.c),)
  $(error Unity missing. Run: git submodule update --init)
endif

HOST_CC ?= gcc
CFLAGS  := -std=gnu17 -O1 -g -Wall -Wextra -Werror \
           -fsanitize=address,undefined -fno-sanitize-recover=all \
           -I$(ROOT)/app/inc -I$(UNITY) -I$(GEN)
LDFLAGS := -fsanitize=address,undefined

TESTS := $(patsubst test_%.c,$(OUT)/test_%,$(wildcard test_*.c))

.PHONY: all run
all: run

# Runs every test program, and stops at the first that fails
run: $(TESTS)
	@set -e; for t in $(TESTS); do echo "--- $$t"; $$t; done

# Rebuilt when the test, the code under test, its header, the shared test
# vectors or Unity changes
$(OUT)/test_%: test_%.c $(ROOT)/app/src/%.c $(ROOT)/app/inc/%.h \
               $(GEN)/link_protocol_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

# The shared test vectors, which the Python tests read too, as a C header
$(GEN)/link_protocol_vectors.h: $(VEC)/link_protocol.json \
                                $(VEC)/gen_c_vectors.py
	@mkdir -p $(@D)
	python3 $(VEC)/gen_c_vectors.py $< $@

