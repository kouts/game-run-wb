DOCKER ?= docker
PYTHON ?= python3
CPPCHECK ?= cppcheck
SMOKE_ARGS ?= --native --workflow core-suite
SANITIZER_FLAGS := -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all

export DOCKER PYTHON CC CFLAGS LDFLAGS
include config/product.mk
export APP_DISPLAY_NAME APP_FILE_STEM
SOURCE_REVISION := $(or $(SOURCE_REVISION),$(shell cat SOURCE_REVISION 2>/dev/null),$(shell git describe --always --dirty --abbrev=12 2>/dev/null),unrecorded)
export SOURCE_REVISION
ifneq ($(origin RELEASE_DATE),undefined)
export RELEASE_DATE
endif
ifneq ($(origin NATIVE_CFLAGS),undefined)
export NATIVE_CFLAGS
endif
ifneq ($(origin NATIVE_LDFLAGS),undefined)
export NATIVE_LDFLAGS
endif
reviewed_translations := $(wildcard assets/catalogs/independent/translations/*.json)
toolchain = ./scripts/run-toolchain.sh "$(CURDIR)" make -f Makefile.docker

.PHONY: all build package test test-sanitize lint compdb doctor smoke guest-test
all: build

build:
	$(toolchain) all

package:
	$(toolchain) release-native

test:
	$(PYTHON) scripts/build-catalog.py check $(reviewed_translations)
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/host/catalog-builder.py
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/host/shorten-relocations.py
	sh tests/host/saved-list.sh
	$(PYTHON) scripts/host-tests.py saved-list-file
	sh tests/host/repository.sh
	$(PYTHON) scripts/host-tests.py repository-draft
	sh tests/host/native-settings.sh
	$(PYTHON) scripts/host-tests.py native-file-stream
	$(PYTHON) scripts/host-tests.py native-text-line
	$(PYTHON) scripts/host-tests.py native-tags
	$(PYTHON) scripts/host-tests.py native-preview-files
	$(PYTHON) scripts/host-tests.py game-list
	$(PYTHON) scripts/host-tests.py session-choices
	$(PYTHON) scripts/host-tests.py file-replacement
	$(PYTHON) scripts/host-tests.py game-launch
	$(PYTHON) scripts/host-tests.py string-helpers
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) -m unittest discover -s tests/winuae -p 'test_*.py'

test-sanitize:
	$(MAKE) test CC=clang CFLAGS="$(CFLAGS) $(SANITIZER_FLAGS)" LDFLAGS="$(LDFLAGS) $(SANITIZER_FLAGS)"

lint:
	$(PYTHON) scripts/build-catalog.py check $(reviewed_translations)
	@command -v "$(CPPCHECK)" >/dev/null 2>&1 || { \
		printf 'Could not find Cppcheck executable "%s". Install Cppcheck or set CPPCHECK to its path.\n' "$(CPPCHECK)" >&2; \
		exit 1; \
	}
	$(PYTHON) scripts/host-tests.py native-headers
	"$(CPPCHECK)" --enable=unusedFunction --std=c99 --platform=unix32 -D_NO_INLINE -Ibuild -Ibuild/clangd-ndk --quiet src

compdb:
	$(PYTHON) scripts/host-tests.py compdb $(if $(filter native,$(COMPDB_SCOPE)),--native)

doctor:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) scripts/doctor.py $(addprefix --,$(DOCTOR_SCOPE))

smoke:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/winuae/smoke.py $(SMOKE_ARGS)

guest-test:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/winuae/suite.py $(or $(CASES),quick) $(SUITE_ARGS)
