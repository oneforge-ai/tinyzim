CFLAGS = -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g
LDFLAGS = -fsanitize=address,undefined

# The static library: no sanitizer, so that nm shows only the code of
# tinyzim.
LIB_CFLAGS = -std=c11 -Wall -Wextra -Werror -O2 -g
# The 32-bit build: the code that needs no zstd and no lzma.
M32_CFLAGS = -m32 -std=c11 -Wall -Wextra -Werror -O2 -g
# The decoders of the library: libzstd and liblzma of the system.
CODEC_LIBS = -lzstd -llzma

BUILD = build
LIB = libtinyzim.a
# The shared library: the code of the static library, with -fPIC
# and -fvisibility=hidden. include/tinyzim.h sets the visibility "default"
# for its functions, so the library exports only them, and no internal
# function (tz__*). -Wl,-z,defs: each symbol that the code uses must come
# from the library or from CODEC_LIBS.
SHARED = $(BUILD)/libtinyzim.so
SHARED_CFLAGS = $(LIB_CFLAGS) -fPIC -fvisibility=hidden
ABI_VERSION := $(shell awk '$$2 == "TZ_ABI_VERSION" { print $$3 }' include/tinyzim.h)
SONAME = libtinyzim.so.$(ABI_VERSION)
EXPORTS = src/libtinyzim.map

SRC = src/io.c src/archive.c src/entry.c src/content.c src/checksum.c
HDR = include/tinyzim.h src/internal.h
INC = -Iinclude
# The command-line tool: it uses only the public header (-Iinclude, and no
# -Isrc).
CLI = cli/tinyzim.c

LIB_OBJ = $(SRC:src/%.c=$(BUILD)/lib/%.o) $(BUILD)/lib/codec.o
ASAN_OBJ = $(SRC:src/%.c=$(BUILD)/asan/%.o) $(BUILD)/asan/codec.o
M32_OBJ = $(SRC:src/%.c=$(BUILD)/m32/%.o) $(BUILD)/m32/codec_none.o
PIC_OBJ = $(SRC:src/%.c=$(BUILD)/pic/%.o) $(BUILD)/pic/codec.o
TEST_SHA = tests/sha256.c tests/sha256.h
TEST_CLUSTER_WARNINGS = -Wno-error=unused-but-set-variable

.PHONY: check check-ref check-lib check-m32 check-fuzz check-fuzz-articles \
	check-large check-4g check-4g-blobs check-4g-window check-shared \
	check-python check-carry-on lib shared tinyzim clean

# The change test with a seed: make check-fuzz SEED=<n> N=<count>.
SEED ?= 1
N ?= 500

# The test files are in $TINYZIM_DATA (scripts/get-data.sh downloads them).
# The check fails, and does not skip, when TINYZIM_DATA is not set or a file
# is absent.
check: lib $(BUILD)/asan/test_tinyzim $(BUILD)/asan/test_entries \
		$(BUILD)/asan/test_content $(BUILD)/asan/tz-info \
		$(BUILD)/asan/tz-list $(BUILD)/asan/tz-dump \
		$(BUILD)/asan/test_check $(BUILD)/asan/tinyzim $(BUILD)/tinyzim \
		$(BUILD)/asan/test_articles $(BUILD)/asan/tz-articles \
		$(BUILD)/asan/test_cluster $(BUILD)/asan/tz-clusters \
		$(BUILD)/mk-big-cluster $(BUILD)/asan/test_lists \
		$(BUILD)/asan/tz-lists $(BUILD)/asan/test_handles
	bash tests/test-data-scripts.sh
	bash tests/check-data.sh
	bash tests/test-large-scripts.sh $(BUILD)/tinyzim
	$(MAKE) --no-print-directory check-ref
	bash tests/check-lib.sh $(LIB)
	$(BUILD)/asan/test_tinyzim
	$(BUILD)/asan/test_entries
	$(BUILD)/asan/test_content
	$(BUILD)/asan/test_articles
	$(BUILD)/asan/test_cluster
	$(BUILD)/asan/test_lists
	bash tests/check-header.sh $(BUILD)/asan/tz-info
	bash tests/check-entries.sh $(BUILD)/asan/tz-list
	bash tests/check-content.sh $(BUILD)/asan/tz-dump
	bash tests/check-clusters.sh $(BUILD)/asan/tz-clusters
	bash tests/check-big-cluster.sh $(BUILD)/mk-big-cluster $(BUILD)/tinyzim
	$(BUILD)/asan/test_check "$$TINYZIM_DATA/withns/small.zim" \
		"$$TINYZIM_DATA/noTitleListingV0/small.zim"
	bash tests/check-cli.sh $(BUILD)/asan/tinyzim
	bash tests/check-invalid.sh $(BUILD)/asan/tinyzim
	python3 tests/check-fixed-md5.py $(BUILD)/asan/tinyzim
	python3 tests/check-fuzz.py $(BUILD)/asan/tinyzim 1 100
	bash tests/check-articles.sh $(BUILD)/asan/tz-articles $(BUILD)/asan/tinyzim
	python3 tests/check-listings.py $(BUILD)/asan/tinyzim
	python3 tests/check-fuzz-articles.py $(BUILD)/asan/tinyzim 1 100
	python3 tests/check-lists.py $(BUILD)/asan/tz-lists $(BUILD)/asan/tinyzim
	bash tests/check-find-max.sh $(BUILD)/asan/tinyzim
	python3 tests/check-defects.py $(BUILD)/asan
	python3 tests/check-extract.py $(BUILD)/asan/tinyzim
	python3 tests/check-extract.py $(BUILD)/tinyzim
	$(MAKE) --no-print-directory check-shared

# The large file: the file of data/files-large.txt in
# $TINYZIM_DATA_LARGE (scripts/get-data.sh --large), with the release build
# (tests/check-large.sh). It fails, and does not skip, when
# TINYZIM_DATA_LARGE is not set or the file is absent. The controls:
# LARGE_SAMPLE=<a changed copy of tests/large-cat.txt>, and SPLIT_DROP=ab
# (the split copy has no chunk "ab").
LARGE_SAMPLE ?= tests/large-cat.txt
SPLIT_CHUNKS ?= 4
SPLIT_DROP ?=
# The memory limits (tests/check-large-memory.sh): the peak RSS in
# KiB of "tinyzim cat" of the largest content, and of "tinyzim check". The
# measured values are 77568 and 4608 KiB (README, "The memory"). The
# control: MEM_LIMIT_CAT_KB=1024 or MEM_LIMIT_CHECK_KB=1024 makes the check
# fail.
MEM_LIMIT_CAT_KB ?= 96000
MEM_LIMIT_CHECK_KB ?= 6144
check-large: $(BUILD)/tinyzim
	bash tests/check-large.sh $(BUILD)/tinyzim $(LARGE_SAMPLE) $(SPLIT_CHUNKS) $(SPLIT_DROP)
	bash tests/check-large-memory.sh $(BUILD)/tinyzim $(MEM_LIMIT_CAT_KB) $(MEM_LIMIT_CHECK_KB)

# Positions above 4 GiB: tests/mk-4g.c writes two sparse
# archives into a new folder of ${TMPDIR:-/tmp}: one.zim (one file of more
# than 4 GiB) and split.zimaa to split.zimac (chunks below 4 GiB, with a sum
# above 4 GiB). tests/test_4g.c reads each of them in the 64-bit build and
# in the -m32 build (tests/check-4g.sh). The script removes the archives
# and the folder at its end.
check-4g: $(BUILD)/mk-4g $(BUILD)/asan/test_4g $(BUILD)/m32/test_4g
	bash tests/check-4g.sh $(BUILD)/mk-4g $(BUILD)/asan/test_4g $(BUILD)/m32/test_4g

# Blob offsets that cross 4 GiB in one extended cluster:
# tests/mk-blobs4g.c writes the sparse archive blobs.zim into a new folder
# of ${TMPDIR:-/tmp}: one extended cluster with no compression and blobs of
# 3 GiB, 2 GiB, and a small text, so that the blob offsets cut to 32 bits
# are not in increasing order (tests/blobs4g.h). tests/test_blobs4g.c reads
# each blob with the cluster reader and its size with tz_content, in the
# 64-bit build and in the -m32 build (tests/check-4g-blobs.sh). The script
# removes the archive and the folder at its end.
check-4g-blobs: $(BUILD)/mk-blobs4g $(BUILD)/asan/test_blobs4g $(BUILD)/m32/test_blobs4g
	bash tests/check-4g-blobs.sh $(BUILD)/mk-blobs4g $(BUILD)/asan/test_blobs4g $(BUILD)/m32/test_blobs4g

# A new window of blob offsets at a position above 4 GiB:
# tests/mk-window4g.c writes the sparse archive window.zim into a new folder
# of ${TMPDIR:-/tmp}: one extended cluster with no compression, a first blob
# of 4 GiB + 1 MiB, and 20000 small blobs (tests/window4g.h). The cluster
# reader keeps TZ_WINDOW blob offsets, so it reads a new window two times.
# tests/test_window4g.c reads each blob with the cluster reader, in the
# 64-bit build and in the -m32 build (tests/check-4g-window.sh). The script
# removes the archive and the folder at its end.
check-4g-window: $(BUILD)/mk-window4g $(BUILD)/asan/test_window4g $(BUILD)/m32/test_window4g
	bash tests/check-4g-window.sh $(BUILD)/mk-window4g $(BUILD)/asan/test_window4g $(BUILD)/m32/test_window4g

# The reference reader ref/zimref.py: its self-test, and its run on each
# file of $TINYZIM_DATA.
check-ref:
	python3 tests/test_zimref.py
	bash tests/check-ref.sh

# The change test with a seed: N copies of withns/small.zim with random
# changes from SEED, and tinyzim check and tinyzim ls on each copy
# (tests/check-fuzz.py). make check runs it with SEED=1 and N=100.
check-fuzz: $(BUILD)/asan/tinyzim
	python3 tests/check-fuzz.py $(BUILD)/asan/tinyzim $(SEED) $(N)

# The change test with a seed of the listings: N copies of
# noTitleListingV0/small.zim and N copies of nons/small.zim with random
# changes from SEED, and tinyzim find-article, find-title, and check on each
# copy (tests/check-fuzz-articles.py). make check runs it with SEED=1 and
# N=100.
check-fuzz-articles: $(BUILD)/asan/tinyzim
	python3 tests/check-fuzz-articles.py $(BUILD)/asan/tinyzim $(SEED) $(N)

# The shared library: the exported functions of
# build/libtinyzim.so (nm -D) must be the functions of include/tinyzim.h
# (tests/check-shared.py exports). Then the test with ctypes
# (tests/check-shared.py run) loads each part tests/shared_*.py, compares
# the results with zimref.py on each valid file of $TINYZIM_DATA, checks
# the size and the field offsets of each struct of the header against the
# C compiler, and fails when a function of the header was not called.
# Before them, tests/test_check_shared.py tests how the script finds the
# structs of a header.
check-shared: $(SHARED)
	python3 tests/test_check_shared.py
	python3 tests/check-shared.py exports $(SHARED) include/tinyzim.h
	CC="$(CC)" python3 tests/check-shared.py run $(SHARED) include/tinyzim.h
	CC="$(CC)" bash tests/check-soname.sh $(SHARED)

PY_MODULES = $(wildcard python/tinyzim/*.py)
PY = $(BUILD)/python
PY_ASAN = $(BUILD)/python-asan
PY_LIB = tinyzim/_libtinyzim.so
SANITIZER_DIR = $(BUILD)/sanitizer-runtime
PIC_ASAN_CFLAGS = $(CFLAGS) -fno-sanitize-recover=all -fPIC -fvisibility=hidden
PIC_ASAN_OBJ = $(SRC:src/%.c=$(BUILD)/pic-asan/%.o) $(BUILD)/pic-asan/codec.o

check-python: $(PY)/$(PY_LIB) $(PY_ASAN)/$(PY_LIB) $(BUILD)/count-decoders.so
	@mkdir -p $(SANITIZER_DIR)
	ldd $(PY_ASAN)/$(PY_LIB) | awk '$$1 ~ /^lib(a|ub)san\.so\./ { print $$1, $$3 }' \
		| while read -r name path; do ln -sf "$$path" "$(SANITIZER_DIR)/$${name%.so.*}.so"; done
	printf '#!/bin/sh\nexec $(CC) -B"%s/" "$$@"\n' "$(CURDIR)/$(SANITIZER_DIR)" \
		> $(SANITIZER_DIR)/sanitizer-cc
	chmod +x $(SANITIZER_DIR)/sanitizer-cc
	PATH="$(CURDIR)/$(SANITIZER_DIR):$$PATH" CC=sanitizer-cc \
		bash tests/check-python.sh $(PY) $(PY_ASAN) $(BUILD)/count-decoders.so

$(PY)/$(PY_LIB): $(SHARED) $(PY_MODULES)
	@mkdir -p $(@D)
	cp $(PY_MODULES) $(@D)
	cp $(SHARED) $@

$(PY_ASAN)/$(PY_LIB): $(PIC_ASAN_OBJ) $(PY_MODULES)
	@mkdir -p $(@D)
	cp $(PY_MODULES) $(@D)
	$(CC) -shared $(LDFLAGS) $(PIC_ASAN_OBJ) $(CODEC_LIBS) -o $@

$(BUILD)/pic-asan/%.o: src/%.c $(HDR)
	@mkdir -p $(@D)
	$(CC) $(PIC_ASAN_CFLAGS) $(INC) -c $< -o $@

$(BUILD)/count-decoders.so: tests/count-decoders.c
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) -fPIC -shared $< -Wl,--no-as-needed $(CODEC_LIBS) -o $@

CARRY = contrib/carry-on
CARRY_H = $(BUILD)/carry-on/czim.h
CARRY_SRC = $(CARRY)/czim_tinyzim.c tests/test_czim.c tests/sha256.c
CARRY_DEPS = $(CARRY_SRC) $(CARRY_H) include/tinyzim.h tests/sha256.h
CARRY_FLAGS = -pthread $(INC) -I$(BUILD)/carry-on -Itests \
	-Wl,--wrap=ZSTD_createDStream,--wrap=lzma_stream_decoder

check-carry-on: $(BUILD)/test_czim $(BUILD)/asan/test_czim
	python3 tests/check-carry-on.py $(BUILD)/test_czim $(BUILD)/asan/test_czim

$(CARRY_H): FORCE
	python3 tests/check-carry-on.py --header $@

FORCE:

$(BUILD)/test_czim: $(CARRY_DEPS) $(LIB)
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) $(CARRY_FLAGS) $(CARRY_SRC) $(LIB) $(CODEC_LIBS) -o $@

$(BUILD)/asan/test_czim: $(CARRY_DEPS) $(ASAN_OBJ)
	$(CC) $(CFLAGS) -fno-sanitize-recover=all $(CARRY_FLAGS) $(CARRY_SRC) \
		$(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

# The rules of the library with nm: no exit, no abort, no print, no global
# data.
check-lib: lib
	bash tests/check-lib.sh $(LIB)

# A compile with -m32 of the library and of its unit test, and a run of the
# unit test.
check-m32: $(BUILD)/m32/test_tinyzim $(BUILD)/m32/test_entries \
		$(BUILD)/m32/test_content $(BUILD)/m32/test_check \
		$(BUILD)/m32/test_articles $(BUILD)/m32/test_cluster \
		$(BUILD)/m32/test_lists
	$(BUILD)/m32/test_tinyzim
	$(BUILD)/m32/test_entries
	$(BUILD)/m32/test_content
	$(BUILD)/m32/test_check
	$(BUILD)/m32/test_articles
	$(BUILD)/m32/test_cluster
	$(BUILD)/m32/test_lists

lib: $(LIB)

shared: $(SHARED)

$(SHARED): $(PIC_OBJ) $(EXPORTS)
	$(CC) -shared -Wl,-z,defs -Wl,-soname,$(SONAME) \
		-Wl,--version-script=$(EXPORTS) $(PIC_OBJ) $(CODEC_LIBS) -o $@
	ln -sf $(@F) $(BUILD)/$(SONAME)

# The command-line tool, with no sanitizer: build/tinyzim.
tinyzim: $(BUILD)/tinyzim

$(LIB): $(LIB_OBJ)
	rm -f $@
	ar rcs $@ $(LIB_OBJ)

$(BUILD)/lib/%.o: src/%.c $(HDR)
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) $(INC) -c $< -o $@

$(BUILD)/asan/%.o: src/%.c $(HDR)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(BUILD)/pic/%.o: src/%.c $(HDR)
	@mkdir -p $(@D)
	$(CC) $(SHARED_CFLAGS) $(INC) -c $< -o $@

$(BUILD)/m32/%.o: src/%.c $(HDR)
	@mkdir -p $(@D)
	$(CC) $(M32_CFLAGS) $(INC) -c $< -o $@

$(BUILD)/asan/test_tinyzim: tests/test_tinyzim.c $(ASAN_OBJ) $(HDR)
	$(CC) $(CFLAGS) $(INC) tests/test_tinyzim.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-info: tests/tz-info.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/tz-info.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/test_entries: tests/test_entries.c $(ASAN_OBJ) $(HDR)
	$(CC) $(CFLAGS) $(INC) tests/test_entries.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-list: tests/tz-list.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/tz-list.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/test_content: tests/test_content.c $(ASAN_OBJ) $(HDR) $(TEST_SHA)
	$(CC) $(CFLAGS) $(INC) tests/test_content.c tests/sha256.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-dump: tests/tz-dump.c $(ASAN_OBJ) include/tinyzim.h $(TEST_SHA)
	$(CC) $(CFLAGS) $(INC) tests/tz-dump.c tests/sha256.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/tinyzim: $(CLI) $(LIB) include/tinyzim.h
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) $(INC) $(CLI) $(LIB) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tinyzim: $(CLI) $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) $(CLI) $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/test_check: tests/test_check.c $(ASAN_OBJ) $(HDR)
	$(CC) $(CFLAGS) $(INC) tests/test_check.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/test_articles: tests/test_articles.c $(ASAN_OBJ) $(HDR)
	$(CC) $(CFLAGS) $(INC) tests/test_articles.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-articles: tests/tz-articles.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/tz-articles.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

# The list handle: its unit test on small archives
# (test_lists), and the compare of the ranges of prefixes with the bytes of
# the lists that zimref.py reads (tz-lists, with tests/check-lists.py).
$(BUILD)/asan/test_lists: tests/test_lists.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/test_lists.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-lists: tests/tz-lists.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/tz-lists.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

# The handles and the open files: tests/check-defects.py makes the
# archives and runs it.
$(BUILD)/asan/test_handles: tests/test_handles.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/test_handles.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/m32/test_lists: tests/test_lists.c $(M32_OBJ) include/tinyzim.h
	$(CC) $(M32_CFLAGS) $(INC) tests/test_lists.c $(M32_OBJ) -o $@

# The cluster reader: its unit test, the compare with zimref.py
# dump (tz-clusters), and the writer of the archive with one Zstandard
# cluster of 64 MiB (mk-big-cluster, with no sanitizer).
$(BUILD)/asan/test_cluster: tests/test_cluster.c $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(TEST_CLUSTER_WARNINGS) $(INC) tests/test_cluster.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/asan/tz-clusters: tests/tz-clusters.c $(ASAN_OBJ) include/tinyzim.h $(TEST_SHA)
	$(CC) $(CFLAGS) $(INC) tests/tz-clusters.c tests/sha256.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/mk-big-cluster: tests/mk-big-cluster.c
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) tests/mk-big-cluster.c -lzstd -o $@

$(BUILD)/mk-4g: tests/mk-4g.c tests/zim4g.h
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) tests/mk-4g.c -o $@

$(BUILD)/asan/test_4g: tests/test_4g.c tests/zim4g.h $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/test_4g.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/m32/test_4g: tests/test_4g.c tests/zim4g.h $(M32_OBJ) include/tinyzim.h
	$(CC) $(M32_CFLAGS) $(INC) tests/test_4g.c $(M32_OBJ) -o $@

$(BUILD)/mk-blobs4g: tests/mk-blobs4g.c tests/blobs4g.h
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) tests/mk-blobs4g.c -o $@

$(BUILD)/asan/test_blobs4g: tests/test_blobs4g.c tests/blobs4g.h $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/test_blobs4g.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/m32/test_blobs4g: tests/test_blobs4g.c tests/blobs4g.h $(M32_OBJ) include/tinyzim.h
	$(CC) $(M32_CFLAGS) $(INC) tests/test_blobs4g.c $(M32_OBJ) -o $@

$(BUILD)/mk-window4g: tests/mk-window4g.c tests/window4g.h
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) tests/mk-window4g.c -o $@

$(BUILD)/asan/test_window4g: tests/test_window4g.c tests/window4g.h $(ASAN_OBJ) include/tinyzim.h
	$(CC) $(CFLAGS) $(INC) tests/test_window4g.c $(ASAN_OBJ) $(LDFLAGS) $(CODEC_LIBS) -o $@

$(BUILD)/m32/test_window4g: tests/test_window4g.c tests/window4g.h $(M32_OBJ) include/tinyzim.h
	$(CC) $(M32_CFLAGS) $(INC) tests/test_window4g.c $(M32_OBJ) -o $@

$(BUILD)/m32/test_cluster: tests/test_cluster.c $(M32_OBJ) include/tinyzim.h
	$(CC) $(M32_CFLAGS) $(TEST_CLUSTER_WARNINGS) -DTZ_TEST_NO_CODECS $(INC) tests/test_cluster.c $(M32_OBJ) -o $@

$(BUILD)/m32/test_articles: tests/test_articles.c $(M32_OBJ) $(HDR)
	$(CC) $(M32_CFLAGS) $(INC) tests/test_articles.c $(M32_OBJ) -o $@

$(BUILD)/m32/test_check: tests/test_check.c $(M32_OBJ) $(HDR)
	$(CC) $(M32_CFLAGS) $(INC) tests/test_check.c $(M32_OBJ) -o $@

$(BUILD)/m32/test_tinyzim: tests/test_tinyzim.c $(M32_OBJ) $(HDR)
	$(CC) $(M32_CFLAGS) $(INC) tests/test_tinyzim.c $(M32_OBJ) -o $@

$(BUILD)/m32/test_entries: tests/test_entries.c $(M32_OBJ) $(HDR)
	$(CC) $(M32_CFLAGS) $(INC) tests/test_entries.c $(M32_OBJ) -o $@

# The test of the -m32 build has no zstd and no lzma (TZ_TEST_NO_CODECS).
$(BUILD)/m32/test_content: tests/test_content.c $(M32_OBJ) $(HDR) $(TEST_SHA)
	$(CC) $(M32_CFLAGS) -DTZ_TEST_NO_CODECS $(INC) tests/test_content.c tests/sha256.c $(M32_OBJ) -o $@

clean:
	rm -rf $(BUILD) $(LIB)
