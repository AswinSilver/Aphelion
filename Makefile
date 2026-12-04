CC ?= gcc
# GNU make supplies a built-in `CC=cc`; prefer GCC for the documented default
# while still honoring an explicit command-line or environment override.
ifeq ($(origin CC),default)
CC := gcc
endif
TARGET ?= aphelion
PYTHON ?= python
# CC and PYTHON name single executables, including paths containing spaces.
# Forward slashes work in native Windows programs and in MSYS/Git Bash.
CC_COMMAND = $(subst \,/,$(CC))
PYTHON_COMMAND = $(subst \,/,$(PYTHON))

# Optional modules.  ACSL (native cryptography) needs OpenSSL libcrypto; ANSL
# TLS needs OpenSSL libssl.  Both default to on so an ordinary `make` keeps the
# historical feature set.  ANSL's IP, CIDR, DNS, TCP, and plain HTTP support
# never needs OpenSSL.
APHELION_ENABLE_ACSL ?= 1
APHELION_ENABLE_ANSL_TLS ?= 1

# OpenSSL provides ACSL hashing, HMAC, AEAD ciphers, and PBKDF2, and the TLS
# inspection in ANSL.  The documented toolchains put its headers, libssl, and
# libcrypto on the default search path; set OPENSSL_CFLAGS/OPENSSL_LIBS to
# point at a custom prefix.
OPENSSL_CFLAGS ?=
# Leave OPENSSL_LIBS empty to let the build choose the libraries each enabled
# module needs.  Set it to override discovery, for example
# "-LC:/mingw32/opt/lib -lssl -lcrypto".
OPENSSL_LIBS ?=
ifneq ($(APHELION_ENABLE_ACSL)$(APHELION_ENABLE_ANSL_TLS),00)
APHELION_OPENSSL_CFLAGS := $(OPENSSL_CFLAGS)
else
APHELION_OPENSSL_CFLAGS :=
endif
ifneq ($(strip $(OPENSSL_LIBS)),)
APHELION_OPENSSL_LIBS := $(OPENSSL_LIBS)
else
APHELION_OPENSSL_LIBS :=
ifneq ($(APHELION_ENABLE_ACSL)$(APHELION_ENABLE_ANSL_TLS),00)
APHELION_OPENSSL_LIBS += -lcrypto
endif
ifneq ($(APHELION_ENABLE_ANSL_TLS),0)
APHELION_OPENSSL_LIBS += -lssl
endif
endif

# `override` keeps the vendored Argon2 and OpenSSL include paths when CI passes
# CPPFLAGS on the command line (command-line values otherwise replace +=).
override CPPFLAGS += -Iinclude -Ithird_party/argon2/include \
	$(APHELION_OPENSSL_CFLAGS) \
	-DAPHELION_ENABLE_ACSL=$(APHELION_ENABLE_ACSL) \
	-DAPHELION_ENABLE_ANSL_TLS=$(APHELION_ENABLE_ANSL_TLS)
override CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror
LDFLAGS ?=

# MinGW's runtime supplies the math functions directly; Unix-like toolchains
# need the separate libm dependency.  TARGET remains the portable base name,
# so TARGET=aphelion produces aphelion.exe on Windows.
ifeq ($(OS),Windows_NT)
EXEEXT ?= .exe
LDLIBS ?=
LDLIBS += -lshell32 -lws2_32
# GNU make defaults RM to `rm -f`.  Native Windows toolchains often ship no
# rm.exe, so fall back to cmd.exe's built-in delete.  A user-supplied RM is
# always honored.
ifeq ($(origin RM),default)
ifeq ($(strip $(shell rm --version 2>NUL)),)
RM := cmd /C del /Q /F
APHELION_RM_NEEDS_BACKSLASHES := 1
endif
endif
else
EXEEXT ?=
LDLIBS ?=
LDLIBS += -lm -pthread
endif
LDLIBS += $(APHELION_OPENSSL_LIBS)

# GNU make does not treat command-line variable changes as out-of-date
# prerequisites, so objects built for one feature/compiler flag combination
# could silently be reused for another.  Compare the effective flags with a
# recorded stamp: a mismatch adds a phony prerequisite that forces every object
# and the binary to be rebuilt.  The stamp is rewritten only after a successful
# link, so a failed build is retried with the same flags.  This content check
# also avoids relying on file timestamps, which MinGW make compares at
# one-second resolution.  GNU make >= 4.0 provides $(file).
APHELION_BUILD_FLAGS := $(CC)|$(CPPFLAGS)|$(CFLAGS)|$(LDFLAGS)|$(LDLIBS)
APHELION_BUILD_STAMP := .aphelion-build-flags
APHELION_BUILD_STALE :=
APHELION_BUILD_DEP :=
ifneq ($(file <$(APHELION_BUILD_STAMP)),$(APHELION_BUILD_FLAGS))
APHELION_BUILD_STALE := 1
APHELION_BUILD_DEP := $(APHELION_BUILD_STAMP).stale
.PHONY: $(APHELION_BUILD_DEP)
$(APHELION_BUILD_DEP):
endif

APHELION_BASE_SOURCES := $(filter-out src/acsl%.c src/ansl_tls.c src/ansl_tls_stub.c,$(wildcard src/*.c))
APHELION_ACSL_SOURCES := $(filter src/acsl%.c,$(wildcard src/*.c))
ifeq ($(APHELION_ENABLE_ACSL),1)
SOURCES := $(APHELION_BASE_SOURCES) $(APHELION_ACSL_SOURCES)
else
SOURCES := $(APHELION_BASE_SOURCES)
endif
ifeq ($(APHELION_ENABLE_ANSL_TLS),1)
SOURCES += src/ansl_tls.c
else
SOURCES += src/ansl_tls_stub.c
endif
SOURCES := $(sort $(SOURCES))
OBJECTS := $(SOURCES:.c=.o)
DEPENDENCIES := $(OBJECTS:.o=.d)
BINARY := $(TARGET)$(EXEEXT)
SANITIZE_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer -g
SANITIZE_TARGET := $(TARGET)-sanitize$(EXEEXT)
CLEAN_FILES := $(sort $(wildcard src/*.o) $(wildcard src/*.d) \
	$(wildcard $(BINARY)) $(wildcard $(TARGET)) \
	$(wildcard $(TARGET).exe) $(wildcard $(SANITIZE_TARGET)) \
	$(wildcard $(TARGET)-sanitize) $(wildcard $(TARGET)-sanitize.exe) \
	$(wildcard $(APHELION_BUILD_STAMP)))
ifdef APHELION_RM_NEEDS_BACKSLASHES
CLEAN_PATHS := $(foreach file,$(CLEAN_FILES),"$(subst /,\,$(file))")
else
CLEAN_PATHS := $(foreach file,$(CLEAN_FILES),'$(file)')
endif
empty :=
space := $(empty) $(empty)
escape_spaces = $(subst $(space),\$(space),$(1))

.PHONY: all build test sanitize clean $(call escape_spaces,$(SANITIZE_TARGET))

all: build

build: $(call escape_spaces,$(BINARY))

$(call escape_spaces,$(BINARY)): $(OBJECTS) $(APHELION_BUILD_DEP)
	"$(CC_COMMAND)" $(LDFLAGS) -o "$@" $(OBJECTS) $(LDLIBS)
	@$(if $(APHELION_BUILD_STALE),$(file >$(APHELION_BUILD_STAMP),$(APHELION_BUILD_FLAGS)))

src/%.o: src/%.c $(APHELION_BUILD_DEP)
	"$(CC_COMMAND)" $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o "$@" "$<"

test: build
	# Resolve the artifact with native Python, not make's MSYS-style abspath.
	# Quote CC for the C-driver helper's platform-specific argument parser.
	"$(PYTHON_COMMAND)" -c "import os, pathlib, shlex, subprocess, sys; cc = sys.argv[1]; cc = subprocess.check_output(['cygpath', '-m', cc], text=True).strip() if os.name == 'nt' and cc.startswith('/') else cc; os.environ['CC'] = subprocess.list2cmdline([cc]) if os.name == 'nt' else shlex.join([cc]); os.environ['APHELION_TEST_EXECUTABLE'] = str(pathlib.Path(sys.argv[2]).resolve()); import pytest; sys.exit(pytest.main(['-q']))" "$(CC_COMMAND)" "$(BINARY)"

# This is intentionally a real sanitizer link.  If the selected compiler
# lacks AddressSanitizer/UBSan runtime libraries, the command fails instead
# of reporting a misleading successful sanitizer build.
sanitize: $(call escape_spaces,$(SANITIZE_TARGET))

$(call escape_spaces,$(SANITIZE_TARGET)): $(SOURCES)
	"$(CC_COMMAND)" $(CPPFLAGS) $(CFLAGS) $(SANITIZE_FLAGS) $(LDFLAGS) -o "$@" $^ $(LDLIBS)

clean:
ifneq ($(strip $(CLEAN_FILES)),)
	$(RM) $(CLEAN_PATHS)
endif

-include $(DEPENDENCIES)
