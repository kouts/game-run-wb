DOCKER ?= docker
PYTHON ?= python3
SMOKE_ARGS ?= --native --workflow core-suite
SANITIZER_FLAGS := -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all

export DOCKER PYTHON CC CFLAGS LDFLAGS
ifneq ($(origin RELEASE_DATE),undefined)
export RELEASE_DATE
endif
ifneq ($(origin NATIVE_CFLAGS),undefined)
export NATIVE_CFLAGS
endif
ifneq ($(origin NATIVE_LDFLAGS),undefined)
export NATIVE_LDFLAGS
endif
vbcc = ./scripts/run-vbcc.sh "$(CURDIR)" make -f Makefile.docker

.PHONY: all build package test test-sanitize compdb doctor smoke
all: build

build:
	$(vbcc) all

package:
	$(vbcc) release-native

test:
	sh tests/host/saved-list.sh
	$(PYTHON) scripts/host-tests.py saved-list-file
	sh tests/host/repository.sh
	$(PYTHON) scripts/host-tests.py repository-draft
	sh tests/host/native-settings.sh
	$(PYTHON) scripts/host-tests.py game-list
	$(PYTHON) scripts/host-tests.py session-choices
	$(PYTHON) scripts/host-tests.py file-replacement
	$(PYTHON) scripts/host-tests.py game-launch
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) -m unittest discover -s tests/winuae -p 'test_*.py'

test-sanitize:
	$(MAKE) test CC=clang CFLAGS="$(CFLAGS) $(SANITIZER_FLAGS)" LDFLAGS="$(LDFLAGS) $(SANITIZER_FLAGS)"

compdb:
	$(PYTHON) scripts/host-tests.py compdb $(if $(filter native,$(COMPDB_SCOPE)),--native)

doctor:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) scripts/doctor.py $(if $(filter guest,$(DOCTOR_SCOPE)),--guest)

smoke:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/winuae/smoke.py $(SMOKE_ARGS)
