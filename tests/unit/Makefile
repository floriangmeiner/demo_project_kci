# tests/unit/Makefile: host unit tests, built with the PC's gcc and Unity.
#
# Each test_<name>.c here is one test program, linked with app/src/<name>.c
# and Unity. Two have rules of their own: test_crypto_primitives.c tests
# Monocypher itself, so it links Monocypher instead, and test_identity.c
# links Monocypher too, with fixtures/link_keys.h in place of the generated
# key header. Normally run from the repo root with `make test`. Output goes
# to build/test/ at the repo root.
#
# AddressSanitizer and UndefinedBehaviorSanitizer are on, so an out-of-bounds
# read or a signed overflow fails the test even when the result looks right.
#
# See documentation/build_system.md.

ROOT  := ../..
OUT   := $(ROOT)/build/test
UNITY := $(ROOT)/vendors/throwtheswitch/unity/src
MONO  := $(ROOT)/vendors/loupvaillant/monocypher/src
VEC   := $(ROOT)/tests/vectors
GEN   := $(OUT)/gen

ifeq ($(wildcard $(UNITY)/unity.c),)
  $(error Unity missing. Run: git submodule update --init)
endif
ifeq ($(wildcard $(MONO)/monocypher.c),)
  $(error Monocypher missing. Run: git submodule update --init)
endif

HOST_CC ?= gcc
CFLAGS  := -std=gnu17 -O1 -g -Wall -Wextra -Werror \
           -fsanitize=address,undefined -fno-sanitize-recover=all \
           -I$(ROOT)/app/inc -I$(UNITY) -I$(GEN) -I$(MONO) -I$(MONO)/optional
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

# The bootloader stages' shared code, from boot/ instead of app/
$(OUT)/test_boot_%: test_boot_%.c $(ROOT)/boot/src/boot_%.c \
               $(ROOT)/boot/inc/boot_%.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -I$(ROOT)/boot/inc $(filter %.c,$^) $(LDFLAGS) -o $@

# The fault log, with boot_meta.c for its CRC-32
$(OUT)/test_fault_log: test_fault_log.c $(ROOT)/app/src/fault_log.c \
               $(ROOT)/app/inc/fault_log.h $(ROOT)/boot/src/boot_meta.c \
               $(ROOT)/boot/inc/boot_meta.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -I$(ROOT)/boot/inc $(filter %.c,$^) $(LDFLAGS) -o $@

# The update rules, which use the metadata and packet types from boot/inc
# and app/inc
$(OUT)/test_update: test_update.c $(ROOT)/app/src/update.c \
               $(ROOT)/app/inc/update.h $(ROOT)/boot/inc/boot_meta.h \
               $(ROOT)/app/inc/link_packet.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -I$(ROOT)/boot/inc $(filter %.c,$^) $(LDFLAGS) -o $@

# The signed image check, with boot_vectors.c and the real Monocypher
$(OUT)/test_boot_image: test_boot_image.c $(ROOT)/boot/src/boot_image.c \
               $(ROOT)/boot/inc/boot_image.h $(ROOT)/boot/src/boot_vectors.c \
               $(ROOT)/boot/inc/boot_vectors.h \
               $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c \
               $(GEN)/boot_image_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -I$(ROOT)/boot/inc $(filter %.c,$^) $(LDFLAGS) -o $@

# Monocypher against the published vectors in crypto_primitives.json
$(OUT)/test_crypto_primitives: test_crypto_primitives.c $(MONO)/monocypher.c \
               $(MONO)/optional/monocypher-ed25519.c \
               $(GEN)/crypto_primitives_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

# identity.c with the test key path built in, and RFC 8032's public test
# keys in place of the generated key header
$(OUT)/test_identity: test_identity.c $(ROOT)/app/src/identity.c \
               $(ROOT)/app/inc/identity.h fixtures/link_keys.h \
               $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c \
               $(GEN)/crypto_primitives_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -Ifixtures -DLINK_TEST_KEY=1 $(filter %.c,$^) \
	  $(LDFLAGS) -o $@

# The handshake against link_handshake.json, with identity.c and the same
# RFC 8032 keys as test_identity
$(OUT)/test_link_handshake: test_link_handshake.c \
               $(ROOT)/app/src/link_handshake.c \
               $(ROOT)/app/inc/link_handshake.h \
               $(ROOT)/app/src/link_packet.c $(ROOT)/app/inc/link_packet.h \
               $(ROOT)/app/src/identity.c fixtures/link_keys.h \
               $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c \
               $(GEN)/link_handshake_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -Ifixtures -DLINK_TEST_KEY=1 $(filter %.c,$^) \
	  $(LDFLAGS) -o $@

# Answering a Hello, with a fake RNG in place of rng_hw.c and the same
# RFC 8032 keys as test_identity
$(OUT)/test_link_hello: test_link_hello.c $(ROOT)/app/src/link_hello.c \
               $(ROOT)/app/inc/link_hello.h $(ROOT)/app/src/rng.c \
               $(ROOT)/app/inc/rng.h $(ROOT)/app/src/link_handshake.c \
               $(ROOT)/app/inc/link_handshake.h \
               $(ROOT)/app/src/link_packet.c $(ROOT)/app/inc/link_packet.h \
               $(ROOT)/app/src/identity.c fixtures/link_keys.h \
               $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c \
               $(GEN)/link_handshake_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) -Ifixtures -DLINK_TEST_KEY=1 $(filter %.c,$^) \
	  $(LDFLAGS) -o $@

# Secured packets against the "secured" vectors in link_handshake.json
$(OUT)/test_link_secure: test_link_secure.c $(ROOT)/app/src/link_secure.c \
               $(ROOT)/app/inc/link_secure.h $(MONO)/monocypher.c \
               $(GEN)/link_handshake_vectors.h $(UNITY)/unity.c Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

# The shared test vectors, which the Python tests read too, as C headers
$(GEN)/link_protocol_vectors.h: $(VEC)/link_protocol.json \
                                $(VEC)/gen_c_vectors.py
	@mkdir -p $(@D)
	python3 $(VEC)/gen_c_vectors.py $< $@

$(GEN)/crypto_primitives_vectors.h: $(VEC)/crypto_primitives.json \
                                   $(VEC)/gen_c_crypto_vectors.py
	@mkdir -p $(@D)
	python3 $(VEC)/gen_c_crypto_vectors.py $< $@

$(GEN)/boot_image_vectors.h: $(VEC)/boot_image.json \
                             $(VEC)/gen_c_crypto_vectors.py
	@mkdir -p $(@D)
	python3 $(VEC)/gen_c_crypto_vectors.py $< $@

$(GEN)/link_handshake_vectors.h: $(VEC)/link_handshake.json \
                                 $(VEC)/gen_c_crypto_vectors.py
	@mkdir -p $(@D)
	python3 $(VEC)/gen_c_crypto_vectors.py $< $@
