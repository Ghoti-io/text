SUITE := ghoti.io
PROJECT := text

BUILD ?= release
# The version of this library. MINOR_VERSION carries the minor and the patch as
# one dotted string; the two are split out below for the places that need three
# separate integers.
MAJOR_VERSION := 0
MINOR_VERSION := 0.0
VERSION_MINOR_ONLY := $(word 1,$(subst ., ,$(MINOR_VERSION)))
VERSION_PATCH_ONLY := $(or $(word 2,$(subst ., ,$(MINOR_VERSION))),0)
# Substituted into the .pc file; an empty Version: field makes every
# pkg-config version constraint fail.
VERSION := $(MAJOR_VERSION).$(MINOR_VERSION)

# Names this build everywhere: the .pc file, the install directory, the soname
# and the symbol token. It defaults to the major version, so an ordinary build
# of 1.x is "-1" and two majors cannot be loaded into one process by mistake.
# Override it for a build that wants its own identity:  make BRANCH=-dev
BRANCH ?= -$(MAJOR_VERSION)

# What the library reports as its version. The branch is appended only when it
# is not the default, so an ordinary build says "1.2.3" and an overridden one
# says "1.2.3-dev". Computed before BUILD=debug rewrites BRANCH below.
ifeq ($(BRANCH),-$(MAJOR_VERSION))
VERSION_STRING := $(VERSION)
else
VERSION_STRING := $(VERSION)$(BRANCH)
endif

# If BUILD is debug, append -debug.
#
# "override" because BRANCH may have come from the command line, and a
# command-line variable otherwise wins over a plain assignment here: without it
# `make BRANCH=-dev BUILD=debug` produced a debug build carrying the release
# token, whose symbols collide with the release build's.
ifeq ($(BUILD),debug)
    override BRANCH := $(BRANCH)-debug
    override VERSION_STRING := $(VERSION_STRING)-debug
endif

BASE_NAME := lib$(SUITE)-$(PROJECT)$(BRANCH).so
# The symbol namespace token, from BRANCH, so that the token inside every
# exported symbol is the same one that names the .pc file, the install directory
# and the shared library: two versions of the library can then be loaded into
# one process without their symbols colliding.
LIBVER_SYMBOL := $(shell echo "ghotiio_$(PROJECT)$(BRANCH)" | sed 's/[.-]/_/g')

BASE_NAME_PREFIX := lib$(SUITE)-$(PROJECT)$(BRANCH)
SO_NAME := $(BASE_NAME).$(MAJOR_VERSION)
ENV_VARS :=

# PC_INSTALL_PATH names where this project's own .pc file is installed.
# PKG_CONFIG_PATH is the environment's and is never assigned here: make exports
# an inherited variable with whatever value the makefile last gave it, so
# overwriting it handed every sub-make a different PKG_CONFIG_PATH from the
# parent's. The sub-make then derived different flags, found the flag stamp
# changed, and rebuilt everything - which check-rebuild reports as a settled
# tree that will not settle. It showed first under MSYS2, whose login shell
# exports PKG_CONFIG_PATH, and happens on Linux whenever the exported value is
# not exactly the install location. cutil made the same change.
PKG_CONFIG_PATH_ENV := $(PKG_CONFIG_PATH)

# `override` on each of those: BUILD may arrive on the command line, and a
# command-line variable beats a plain makefile assignment, so without it
# `make BUILD=debug` skips the rewrite and builds into ./build/debug --
# outside the platform tree, and a different tree from the one plain `make`
# uses. The platform segment exists to keep linux/mac/win builds apart.

# Detect OS
UNAME_S := $(shell uname -s)

ifeq ($(UNAME_S), Linux)
	OS_NAME := Linux
	LIB_EXTENSION := so
	OS_SPECIFIC_CXX_FLAGS := -shared
	OS_SPECIFIC_LIBRARY_NAME_FLAG := -Wl,-soname,$(SO_NAME)
	TARGET := $(SO_NAME).$(MINOR_VERSION)
	EXE_EXTENSION :=
	# Additional Linux-specific variables
	PC_INSTALL_PATH := /usr/local/share/pkgconfig
	INCLUDE_INSTALL_PATH := /usr/local/include
	LIB_INSTALL_PATH := /usr/local/lib
	PC_INCLUDE_DIR := $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
	PC_LIB_DIR := $(LIB_INSTALL_PATH)/$(SUITE)
	override BUILD := linux/$(BUILD)

else ifeq ($(UNAME_S), Darwin)
	OS_NAME := Mac
	LIB_EXTENSION := dylib
	OS_SPECIFIC_CXX_FLAGS := -shared
	OS_SPECIFIC_LIBRARY_NAME_FLAG := -Wl,-install_name,$(BASE_NAME_PREFIX).dylib
	TARGET := $(BASE_NAME_PREFIX).dylib
	EXE_EXTENSION :=
	# Additional macOS-specific variables
	PC_INSTALL_PATH := /usr/local/share/pkgconfig
	INCLUDE_INSTALL_PATH := /usr/local/include
	LIB_INSTALL_PATH := /usr/local/lib
	PC_INCLUDE_DIR := $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
	PC_LIB_DIR := $(LIB_INSTALL_PATH)/$(SUITE)
	override BUILD := mac/$(BUILD)

else ifeq ($(findstring MINGW32_NT,$(UNAME_S)),MINGW32_NT)  # 32-bit Windows
	OS_NAME := Windows
	LIB_EXTENSION := dll
	OS_SPECIFIC_CXX_FLAGS := -shared
	OS_SPECIFIC_LIBRARY_NAME_FLAG = -Wl,--out-implib,$(APP_DIR)/$(BASE_NAME_PREFIX).dll.a
	TARGET := $(BASE_NAME_PREFIX).dll
	EXE_EXTENSION := .exe
	# Additional Windows-specific variables
	# This is the path to the pkg-config files on MSYS2
	PC_INSTALL_PATH := /mingw32/lib/pkgconfig
	INCLUDE_INSTALL_PATH := /mingw32/include
	LIB_INSTALL_PATH := /mingw32/lib
	BIN_INSTALL_PATH := /mingw32/bin
	# Windows paths for .pc so gcc invoked by mingw can resolve -I/-L (cygpath for MSYS2)
	PC_INCLUDE_DIR = $(shell cygpath -m $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH))
	PC_LIB_DIR = $(shell cygpath -m $(LIB_INSTALL_PATH)/$(SUITE))
	override BUILD := win32/$(BUILD)

else ifeq ($(findstring MINGW64_NT,$(UNAME_S)),MINGW64_NT)  # 64-bit Windows
	OS_NAME := Windows
	LIB_EXTENSION := dll
	OS_SPECIFIC_CXX_FLAGS := -shared
	OS_SPECIFIC_LIBRARY_NAME_FLAG = -Wl,--out-implib,$(APP_DIR)/$(BASE_NAME_PREFIX).dll.a
	TARGET := $(BASE_NAME_PREFIX).dll
	EXE_EXTENSION := .exe
	# Additional Windows-specific variables
	# This is the path to the pkg-config files on MSYS2
	PC_INSTALL_PATH := /mingw64/lib/pkgconfig
	INCLUDE_INSTALL_PATH := /mingw64/include
	LIB_INSTALL_PATH := /mingw64/lib
	BIN_INSTALL_PATH := /mingw64/bin
	# Windows paths for .pc so gcc invoked by mingw can resolve -I/-L (cygpath for MSYS2)
	PC_INCLUDE_DIR = $(shell cygpath -m $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH))
	PC_LIB_DIR = $(shell cygpath -m $(LIB_INSTALL_PATH)/$(SUITE))
	override BUILD := win64/$(BUILD)

else
    $(error Unsupported OS: $(UNAME_S))

endif

# ---------------------------------------------------------------------------
# Installation prefix
#
# Defaults to the system location chosen above. Override it to install
# somewhere else - the suite's bootstrap installs every library into a local
# prefix so that each build resolves its dependencies through pkg-config,
# exactly as a consumer would, rather than through a second code path that
# only in-tree builds exercise.
#
#     make install PREFIX=/path/to/prefix
# ---------------------------------------------------------------------------
ifdef PREFIX
INCLUDE_INSTALL_PATH := $(PREFIX)/include
LIB_INSTALL_PATH := $(PREFIX)/lib
BIN_INSTALL_PATH := $(PREFIX)/bin
PC_INSTALL_PATH := $(PREFIX)/share/pkgconfig
ifeq ($(OS_NAME), Windows)
PC_INCLUDE_DIR = $(shell cygpath -m $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH))
PC_LIB_DIR = $(shell cygpath -m $(LIB_INSTALL_PATH)/$(SUITE))
else
PC_INCLUDE_DIR := $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
PC_LIB_DIR := $(LIB_INSTALL_PATH)/$(SUITE)
endif
# A non-system prefix has no /etc/ld.so.conf.d, and writing to it would need
# root anyway. Everything built here carries an rpath to the prefix instead.
LDCONF_INSTALL_PATH :=
endif

# Dependencies are looked up along the inherited PKG_CONFIG_PATH as well as the
# install location chosen above, so that exporting PKG_CONFIG_PATH works as the
# errors below say it does. The inherited value comes first: it is an explicit
# request for this build, where the install location may be only a default.
PKG_CONFIG_LOOKUP_PATH := $(if $(PKG_CONFIG_PATH_ENV),$(PKG_CONFIG_PATH_ENV):)$(PC_INSTALL_PATH)


# The optimization level is the one thing that distinguishes the two builds'
# compile flags. `release` is what gets installed and what anything linking
# against this library actually runs, so it is compiled for speed; `debug` is
# compiled for stepping through. -g stays in both, because a release build
# that cannot be read in a debugger is a release build nobody can diagnose,
# and the symbols cost only file size.
#
# Until 2026-09 both were -O0. That was never decided: the production build
# doubled as the debugging build early on and nothing revisited it, so the
# `ifeq ($(BUILD),debug)` block above renamed the artifact and changed nothing
# about how it was compiled. The suite-wide floor is now -O2.
#
# Everything that wants a different level appends its own -O after this one,
# since the last -O on the command line wins: `make coverage` passes
# EXTRA_CFLAGS="--coverage -O0" and EXTRA_CFLAGS is last in CFLAGS, the
# sanitizer build carries -O1 in ASAN_UBSAN_FLAGS, and the fuzzers carry -O1
# in FUZZ_SAN, which does not derive from CFLAGS at all.
ifeq ($(BUILD),debug)
OPT_CFLAGS := -O0
else
OPT_CFLAGS := -O2
endif

CXX := g++
# -D_FILE_OFFSET_BITS=64 is the default on a 64-bit target and changes nothing there.  On a 32-bit one it is what makes
# stat() and readdir() work on a file system whose inode numbers or sizes do not fit 32 bits: without it they fail with
# EOVERFLOW ("Value too large for defined data type"), which the Phase 3k run under qemu-i386 met first in
# the tests that list a directory (suite/tools/xarch/text.sh i686).  Nothing in this library's headers or sources names
# off_t, ino_t or struct stat, so the choice cannot change its ABI.
LFS_FLAGS := -D_FILE_OFFSET_BITS=64
CXXFLAGS := -pedantic-errors -Wall -Wextra -Werror -Wno-error=unused-function -Wfatal-errors -std=c++20 -O1 -g $(LFS_FLAGS) $(EXTRA_CXXFLAGS)
CC := cc
CFLAGS := -pedantic-errors -Wall -Wextra -Werror -Wno-error=unused-function -Wfatal-errors -std=c17 $(OPT_CFLAGS) -g $(LFS_FLAGS) $(EXTRA_CFLAGS)
# A 32-bit x86 target does its double arithmetic on the x87 stack by default, in 80 bits, so a color converted there is not the color every other target computes
# (the same mixing of rounding and extended precision, one bit in the last place, which the powerless-hue and tolerance tests then read as a difference). SSE2
# arithmetic is IEEE double, as everywhere else, and every x86 CPU that runs 32-bit code today has it.
FP_TARGET := $(shell $(CC) -dumpmachine 2>/dev/null)
ifneq (,$(filter i386-% i486-% i586-% i686-%,$(FP_TARGET)))
CFLAGS += -msse2 -mfpmath=sse
CXXFLAGS += -msse2 -mfpmath=sse
endif
# Library-specific compile flags (export symbols on Windows, PIC on Linux)
# GTEXT_BUILD enables DLL export on Windows (checked by GTEXT_API macro)
# GTEXT_TEST_BUILD enables export of internal functions for testing (checked by GTEXT_INTERNAL_API macro)
# No -DGTEXT_TEST_BUILD: the shipped library exports its public API and nothing
# else. Tests reach the internals by linking the static archive, which a static
# link can do even for hidden symbols.
ifeq ($(OS_NAME), Windows)
# Everything built here but the library itself links the static archive, so
# the headers must not say dllimport to it: an archive has no __imp_ thunks.
# The library's own objects also get GTEXT_BUILD, which the header tests first.
# See GTEXT_API in macros.h.
CFLAGS += -DGTEXT_STATIC
CXXFLAGS += -DGTEXT_STATIC
endif
LIB_CFLAGS := $(CFLAGS) -fvisibility=hidden -DGTEXT_BUILD $(EXTRA_CFLAGS)
# -DGHOTIIO_CUTIL_ENABLE_MEMORY_DEBUG
LDFLAGS := -L /usr/lib -lstdc++ -lm $(EXTRA_LDFLAGS)
ifdef PREFIX
# So that a library, a test or an example finds its Ghoti.io dependencies in the
# prefix at run time without LD_LIBRARY_PATH.
LDFLAGS += -Wl,-rpath,$(LIB_INSTALL_PATH)/$(SUITE)
ifeq ($(OS_NAME), Windows)
# Windows has no rpath: a program finds its DLLs through PATH. Putting the
# prefix's bin/ on it for everything make runs is the equivalent, so that a
# test or an example finds its dependencies without the caller arranging it.
# Without this they die before main() with 0xC0000135 and make reports 127.
export PATH := $(BIN_INSTALL_PATH):$(PATH)
endif
endif

BUILD_DIR := ./build/$(BUILD)
OBJ_DIR := $(BUILD_DIR)/objects
FLAGS_STAMP := $(OBJ_DIR)/.flags
GEN_DIR := $(BUILD_DIR)/generated
APP_DIR := $(BUILD_DIR)/apps


# Add OS-specific flags
ifeq ($(UNAME_S), Linux)
	LIB_CFLAGS += -fPIC

else ifeq ($(UNAME_S), Darwin)

else ifeq ($(findstring MINGW32_NT,$(UNAME_S)),MINGW32_NT)  # 32-bit Windows

else ifeq ($(findstring MINGW64_NT,$(UNAME_S)),MINGW64_NT)  # 64-bit Windows

else
	$(error Unsupported OS: $(UNAME_S))

endif

# The standard include directories for the project.
INCLUDE := -I include/ -I $(GEN_DIR)/

# Goals that compile and link nothing.  A missing sibling library must not stop
# them: `make clean` needs rm, not cutil, and the $(error) below fires while
# this file is being *read*, so it takes out every target rather than the ones
# that need a dependency.  `clean` is where that is least expected and least
# visible, because nobody reads clean's output - four of the suite's nine
# libraries were found failing it this way during a suite-wide rebuild,
# each reporting that the fix was to run the suite's install, from inside it.
#
# The two `ifndef SKIP_DEP_CHECK` guards below have been here for as long as
# the errors have.  Nothing ever set the variable, so both were inert, which
# is worse than their being absent: the mechanism is visible in the file and
# does nothing, so reading it tells you the case is handled.
#
# $(or $(MAKECMDGOALS),all) is the load-bearing part.  With no goal named,
# MAKECMDGOALS is empty and filter-out over nothing is also empty, so a bare
# `make` would skip the check the error exists for.  Substituting `all` - a
# goal that is not in this list - is what keeps the default build honest.
DEPLESS_GOALS := clean fuzz-clean docs docs-pdf cloc help
ifeq ($(filter-out $(DEPLESS_GOALS),$(or $(MAKECMDGOALS),all)),)
SKIP_DEP_CHECK := 1
endif

# ghoti.io-cutil, for GCU_Allocator.  text used to declare its own copy of that
# vtable because the suite's rules were read as making the library standalone; that was a
# misreading - a dependency inside the suite is fine as long as the graph stays
# a DAG, and cutil is its root. compress, image and model all take the same
# dependency for the same type, and one definition is what lets an allocator
# written for any of them work with all of them.
CUTIL_PC ?= ghoti.io-cutil$(BRANCH)
CUTIL_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(CUTIL_PC) 2>/dev/null)
CUTIL_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(CUTIL_PC) 2>/dev/null)
ifeq ($(strip $(CUTIL_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-cutil was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file. There is deliberately no sibling-checkout fallback: a second resolution path that only in-tree builds exercise is one that silently rots.)
endif
endif
INCLUDE += $(CUTIL_CFLAGS)
# A link dependency, not just a header one: gtext_allocator_default() returns
# cutil's default allocator rather than reimplementing it.
LDFLAGS += $(CUTIL_LIBS)

# ghoti.io-chron, for YAML's !!timestamp.  The type YAML 1.1 defines is a
# calendar date, a wall-clock reading and an offset, and this library used to
# read it with a parser of its own - a hundred lines in yaml_resolve.c that
# were off-spec in five ways, because they had never been held against an
# outside implementation.  Time is not a text format's business, and chron
# owns it for the same reason cutil owns the allocator: one definition, held
# against the reference implementation, rather than a copy per consumer.
#
# The graph stays a DAG: cutil -> chron -> text.
CHRON_PC ?= ghoti.io-chron$(BRANCH)
CHRON_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(CHRON_PC) 2>/dev/null)
CHRON_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(CHRON_PC) 2>/dev/null)
ifeq ($(strip $(CHRON_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-chron was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file. There is deliberately no sibling-checkout fallback: a second resolution path that only in-tree builds exercise is one that silently rots.)
endif
endif
INCLUDE += $(CHRON_CFLAGS)
LDFLAGS += $(CHRON_LIBS)

# ghoti.io-unicode, for the Unicode Character Database and the algorithms over
# it.  This library used to generate its own tables: NFC's composition data
# from UnicodeData.txt, and ID_Start/ID_Continue and General_Category=Zs for
# JSON5's identifiers, from DerivedCoreProperties.txt.  regex generated the
# same tables from the same files with a second generator, and font would have
# been the third - three copies of one dataset with three version pins that
# nothing compared.  unicode holds one copy, one pin and one generator, and
# every property here is read from it.
#
# What did not move: IDNA2008's derived property and UTS #46's mapping, in
# src/idna/tables/.  Those are Unicode standards about host names rather than
# character data, and this is their only consumer (unicode's design.md §15
# decision 4).
#
# The graph stays a DAG: cutil -> unicode -> text.
UNICODE_PC ?= ghoti.io-unicode$(BRANCH)
UNICODE_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(UNICODE_PC) 2>/dev/null)
UNICODE_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(UNICODE_PC) 2>/dev/null)
ifeq ($(strip $(UNICODE_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-unicode was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file. There is deliberately no sibling-checkout fallback: a second resolution path that only in-tree builds exercise is one that silently rots.)
endif
endif
INCLUDE += $(UNICODE_CFLAGS)
LDFLAGS += $(UNICODE_LIBS)

# ghoti.io-regex, for JSONPath match() and search(). Those two functions are
# I-Regexp (RFC 9485), and this is the library that implements it. The call
# is inside src/json/json_path.c; no public header names regex.
#
# regex's own manifest still lists text as optional. That edge is two programs
# in the regex repository - the JSON Schema adapter and its suite runner -
# and it is not a link of either library. This edge is the other one, and it
# is why regex is built first.
#
# The graph stays a DAG: cutil -> unicode -> regex -> text.
REGEX_PC ?= ghoti.io-regex$(BRANCH)
REGEX_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(REGEX_PC) 2>/dev/null)
REGEX_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(REGEX_PC) 2>/dev/null)
ifeq ($(strip $(REGEX_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-regex was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file. There is deliberately no sibling-checkout fallback: a second resolution path that only in-tree builds exercise is one that silently rots.)
endif
endif
INCLUDE += $(REGEX_CFLAGS)
LDFLAGS += $(REGEX_LIBS)

# The external-DTD snapshot fingerprint uses the suite SHA-256 API. Keep the
# implementation in the sibling security library instead of copying hash code.
SECURITY_PC ?= ghoti.io-security$(BRANCH)
SECURITY_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(SECURITY_PC) 2>/dev/null)
SECURITY_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(SECURITY_PC) 2>/dev/null)
ifeq ($(strip $(SECURITY_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-security was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file.)
endif
endif
INCLUDE += $(SECURITY_CFLAGS)
LDFLAGS += $(SECURITY_LIBS)

# ghoti.io-math, for CSS numbers.  A CSS number is converted by math's correctly
# rounded decimal-to-double and written by its shortest round-tripping inverse,
# which are integer arithmetic and read nothing from the host (no locale, no
# rounding mode), so a stylesheet means the same number on every target; the
# conversion this library had before, gtext_number_strtod, goes through the C
# library's strtod and does not.  math depends only on cutil, and the order in
# suite/libraries.txt puts it ahead of this library.
MATH_PC ?= ghoti.io-math$(BRANCH)
MATH_CFLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --cflags $(MATH_PC) 2>/dev/null)
MATH_LIBS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs $(MATH_PC) 2>/dev/null)
ifeq ($(strip $(MATH_CFLAGS)),)
ifndef SKIP_DEP_CHECK
$(error ghoti.io-math was not found by pkg-config. Run suite/install.sh from a checkout of the suite to build and install it into a local prefix, then pass the same PREFIX here - or point PKG_CONFIG_PATH at the directory holding its .pc file. There is deliberately no sibling-checkout fallback: a second resolution path that only in-tree builds exercise is one that silently rots.)
endif
endif
INCLUDE += $(MATH_CFLAGS)
LDFLAGS += $(MATH_LIBS)

# The four above, in one place, because every consumer of this list used to
# carry its own copy and they drifted.  When chron arrived, tools/conformance's
# scripts still asked pkg-config for cutil alone, so `make conformance` stopped
# compiling and nothing noticed - it is not a target `make test` runs.  The same
# thing happened again when unicode arrived: six conformance targets and the
# fuzzers all failed to link, in fourteen hand-written dependency lists.  So the
# Makefile hands the list to the scripts the way it hands them PREFIX, and a
# script with no list refuses rather than falling back to a stale one.
DEP_PCS := $(CUTIL_PC) $(CHRON_PC) $(UNICODE_PC) $(REGEX_PC) $(SECURITY_PC) $(MATH_PC)
DEP_CFLAGS := $(CUTIL_CFLAGS) $(CHRON_CFLAGS) $(UNICODE_CFLAGS) $(REGEX_CFLAGS) $(SECURITY_CFLAGS) $(MATH_CFLAGS)
DEP_LIBS := $(CUTIL_LIBS) $(CHRON_LIBS) $(UNICODE_LIBS) $(REGEX_LIBS) $(SECURITY_LIBS) $(MATH_LIBS)

# Automatically collect all .c source files under the src directory.
SOURCES := $(shell find src -type f -name '*.c')

# Convert each source file path to an object file path.
LIBOBJECTS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(SOURCES))


TESTFLAGS := `PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs --cflags gtest gtest_main`
ifeq ($(OS_NAME), Windows)
# The tests were written against Linux's 8 MiB main-thread stack, and some
# build fixtures with the recursive JSON parser at a max_depth well past the
# default: test-json-to-yaml parses 5000 nested arrays. A PE executable's
# stack is fixed at link time, 2 MiB by MinGW's default, and that fixture
# overflowed it before the code under test ran. Give the tests what they
# assume. The library is not affected; its default max_depth fits either way.
TESTFLAGS += -Wl,--stack,8388608
endif


# The static archive, not -l: a static link resolves hidden symbols, so the
# tests can exercise internals the shared library does not export.
# --whole-archive because anything that registers itself from a constructor is
# otherwise dropped - a plain archive link only pulls in object files that
# something references by name.
TEXTLIBRARY := -Wl,--whole-archive $(APP_DIR)/$(STATIC_TARGET) -Wl,--no-whole-archive

# Valgrind configuration for memory checking
# --fair-sched=yes: valgrind runs one thread at a time, and its default lock
# lets a thread whose time slice ends take the CPU straight back, so a test of
# what one thread can see of another's work (LocaleNumbers.
# AConversionCannotDisturbAnotherThread) either starves one of them or sees the
# other only where it blocks. The fair lock switches wherever a slice ends.
VALGRIND_FLAGS := --fair-sched=yes --leak-check=full --show-leak-kinds=all --track-origins=yes --error-exitcode=1 --suppressions=tools/valgrind.supp

# Sanitizer flags (ASan + UBSan)
#
# -fno-sanitize-recover is what makes the second half of that a gate.  ASan
# aborts on a finding, so `|| exit 1` in the loop below catches it; UBSan by
# default prints a diagnostic and *runs on past the defect*, the process exits
# 0, and the run is reported as clean.  A gate that cannot fail is not a gate.
#
# One list, named once, because the two flags have to agree and a check named
# in only one of them is worse than a check named in neither.  Measured here
# on gcc 14.2, one defect per probe program - a program with two shows only
# whichever aborts first:
#
#   -fsanitize=address,undefined -fno-sanitize-recover=undefined
#       (int)1e30 -> silent, exit 0
#   float-cast-overflow added to -fsanitize= only
#       (int)1e30 -> diagnosed, exit 0
#   float-cast-overflow in both
#       (int)1e30 -> diagnosed, exit 1
#
# The middle row is the trap, and it looks like progress because output
# appears where there was none: -fno-sanitize-recover=undefined does not
# cover a check outside gcc's `undefined` group even when that check is
# explicitly enabled.  float-cast-overflow is in clang's `undefined` and not
# in gcc's, which is how it came to be missing from a build that reads as
# though it asked for everything.
#
# Verify by exit status, never by output.  A firing UBSan gate aborts the
# process before gtest prints anything, so the run contains no
# "[  FAILED  ]" line at all - a summary that counts those reads a firing
# gate as green.
UBSAN_CHECKS := undefined,float-cast-overflow
# -O1, pinned rather than inherited from OPT_CFLAGS, and it must stay last so
# it wins: ASAN_CFLAGS puts these after $(CFLAGS).
#
# Pinned because the level buys the gate nothing and costs it independence.
# Measured on gcc 14.2, one defect per program so that halting at the first
# finding cannot hide a later one: heap-use-after-free, stack-buffer-overflow,
# signed overflow and float-cast-overflow are all caught identically at -O1
# and -O2, with identical reports.  A strict-aliasing violation is caught at
# neither, which is worth saying because it was the argument for inheriting:
# no sanitizer in this toolchain detects one, so running the gate at the
# release level does not buy the aliasing coverage it sounds like it should.
#
# Pinning also keeps this gate and the fuzzers on the same codegen - FUZZ_SAN
# is -O1 too - so a finding reproduces between them, and it stops the gate
# silently changing the next time the release level does.
ASAN_UBSAN_FLAGS := -fsanitize=address,$(UBSAN_CHECKS) \
                    -fno-sanitize-recover=$(UBSAN_CHECKS) \
                    -fno-omit-frame-pointer -g -O1

# Sanitizer build directory
ASAN_BUILD_DIR := $(BUILD_DIR)-asan
ASAN_OBJ_DIR := $(ASAN_BUILD_DIR)/objects
ASAN_FLAGS_STAMP := $(ASAN_OBJ_DIR)/.flags
ASAN_APP_DIR := $(ASAN_BUILD_DIR)/apps

# Sanitizer target names
ASAN_TARGET := $(BASE_NAME_PREFIX)-asan.$(LIB_EXTENSION)
# Soname for the instrumented library: its own filename, since it is only ever
# loaded out of the build tree and never installed.
ifeq ($(UNAME_S),Linux)
	ASAN_LIBRARY_NAME_FLAG := -Wl,-soname,$(ASAN_TARGET)
else
	ASAN_LIBRARY_NAME_FLAG :=
endif
STATIC_TARGET := $(BASE_NAME_PREFIX).a
ASAN_STATIC_TARGET := $(BASE_NAME_PREFIX)-asan.a

# Sanitizer object files and library
ASAN_LIBOBJECTS := $(patsubst src/%.c,$(ASAN_OBJ_DIR)/%.o,$(SOURCES))

####################################################################
# ThreadSanitizer
####################################################################

# A separate tree from the ASan one because the two runtimes cannot be linked
# together, and a separate target because `make test` must not depend on a
# sanitizer this library needs only as a standing guard.
#
# ## What this gate is for, since it is not looking for a known bug
#
# This library has **no mutable state outside the caller's objects**: no
# file-scope variable that is not const, no function-local static, no lazily
# built table, no cache. Every byte a call touches is on its stack, in a
# document the caller owns, or from the allocator the caller supplied. That is
# why its concurrency guarantee can be as strong as it is, and it is a property
# of the code rather than of a lock - there is no lock to inspect.
#
# A property like that needs a gate, because the thing that breaks it is an
# ordinary-looking improvement: a memo on a hot path, a table built on first
# use, a cached default. `make test-asan` cannot see any of it - ASan and UBSan
# detect nothing about data races, measured: a mutex removed from a guarded
# cache in a sibling library passed every ASan run and was reported by
# ThreadSanitizer on the first.
#
# ## Why every test, not the threaded ones
#
# Three test files run threads today and the rest do not, so most of this build
# is instrumentation over single-threaded code that can report nothing. A list
# of "the threaded tests" would be cheaper and is the wrong shape: it is a list
# someone has to remember to extend, and the test that matters is the one that
# grows a thread later. The same argument check-headers makes about globbing
# include/.
#
# ## Two things not to copy from the ASan target
#
# There is no LD_PRELOAD of the runtime here. Linking with -fsanitize=thread
# already puts libtsan first in the executable's NEEDED list, so it buys
# nothing - and it breaks every system() call, because the spawned shell
# inherits the preload and dies. Several tests here shell out to an oracle.
#
# cutil has to be built with ThreadSanitizer too: installed into the prefix the
# tests are linked against with `make install EXTRA_CFLAGS=-fsanitize=thread
# EXTRA_LDFLAGS=-fsanitize=thread` run in cutil (tools/soak/sanitizers-job.sh
# tsan does that, and builds the other dependencies plain beside it). Its atomics
# are functions of cutil, so against a plain cutil ThreadSanitizer cannot see the
# sequentially consistent store and load that publish a lazily compiled grammar in
# css_registry.c, nor the last decrement of a rule index's reference count, and
# reports the read of the compiled grammar and the free of the index as races
# (25, 1 and 141 reports in testCssRegistry, testCssRuleIndexRetain and
# testCssomThreads). They are not races: the grammar and its report are written
# under the registry's lock before the state is stored, and are read only after a
# load that sees that state, and the index is freed by the thread whose decrement
# took the count to zero. The two targets below refuse to run (tools/tsan/
# require-tsan-cutil.sh) when the cutil their programs would load does not
# reference the ThreadSanitizer runtime. `make check-tsan-plants` shows the gate
# reports a race planted in the library, and so shows that the refusal above is
# the only reason a clean run is clean.
#
# LD_PRELOAD *is* cleared, for the same reason the ASan target clears it: a
# desktop-wide preload inherited from the session (Debian sets
# libgtk3-nocsd.so.0) gets ahead of the sanitizer runtime.
TSAN_FLAGS := -fsanitize=thread -fno-omit-frame-pointer -g -O1

TSAN_BUILD_DIR := $(BUILD_DIR)-tsan
TSAN_OBJ_DIR := $(TSAN_BUILD_DIR)/objects
TSAN_FLAGS_STAMP := $(TSAN_OBJ_DIR)/.flags
TSAN_APP_DIR := $(TSAN_BUILD_DIR)/apps

TSAN_TARGET := $(BASE_NAME_PREFIX)-tsan.$(LIB_EXTENSION)
ifeq ($(UNAME_S),Linux)
	TSAN_LIBRARY_NAME_FLAG := -Wl,-soname,$(TSAN_TARGET)
else
	TSAN_LIBRARY_NAME_FLAG :=
endif

TSAN_LIBOBJECTS := $(patsubst src/%.c,$(TSAN_OBJ_DIR)/%.o,$(SOURCES))

####################################################################
# Test discovery
####################################################################

# The static archive, not -l: a static link resolves hidden symbols, so the
# tests can exercise internals the shared library does not export.
# --whole-archive because anything that registers itself from a constructor is
# otherwise dropped - a plain archive link only pulls in object files that
# something references by name.
TEXTLIBRARY := -Wl,--whole-archive $(APP_DIR)/$(STATIC_TARGET) -Wl,--no-whole-archive

# Single shell: discover test sources and compute executable name for each (path|name per line).
# test.cpp -> testText; test-yaml-*.cpp -> testYaml*. Avoids hundreds of $(call test-name) / CreateProcess.
# The gates `make test` runs alongside the tests.  A coverage build clears
# this: --coverage links the gcov runtime, which exports mangle_path, and
# check-symbols is right to reject that in a shipping build but it is not a
# defect in an instrumented one.
ALL_TEST_GATES := check-symbols check-allocators check-allocator-callees check-headers \
	check-fuzz-harnesses \
	check-oracle-env \
	check-idna-tables check-idna-oracle check-nfc-oracle check-ucd-pin \
	check-metaschema check-html-tables check-xhtml-test-data check-foreign-tables \
	check-encoding-tables check-encoding-transcription check-conformance-vectors \
	check-html-quadratic check-fuzz-plant-anchors check-fuzz-seed-generators check-plant-anchors check-css-numbers check-css-libm check-css-grammar-plants \
	check-css-tables check-css-package check-css-grammars check-css-depth check-css-table-objects \
	check-size-shifts check-css-compute check-css-typed check-css-color check-css-color-plants check-css-animation-plants check-css-transition-plants check-css-function-plants check-css-color-cross check-css-presentation check-css-selectors check-css-selector-plants check-css-conditions check-css-condition-plants check-css-atrule-plants check-css-atrules check-cssom check-cssom-plants check-cssom-eval
TEST_GATES ?= $(ALL_TEST_GATES)

# Four of those gates used to exit 0 when they could not run: three printed
# "skipped (no python3 ...)" and four printed "skipped (no third_party/...)".
# Nothing under third_party/ is tracked - it is gitignored and arrives through
# tools/idna/fetch.sh and tools/metaschema/fetch.sh - so the absent case is not
# a rare machine, it is **every clone**, and `make test` reported success with
# half its gates having compared nothing.
#
# The rule for which way a missing tool should go, from regex: a
# gate may skip when the property it checks *cannot exist* in that environment,
# and must fail when the property exists and the gate merely cannot see it. A
# wrong table is wrong whether or not this machine has python3, so exit 0 is a
# false statement about it.
#
# Both macros print the per-gate opt-out rather than offering a global one, so
# that dropping a check is visible in the command someone typed instead of in
# the output of a run that looked like it passed.
#
# The `#` in each banner is escaped as `\#`: this is a variable assignment, and
# make lexes an unescaped `#` as the start of a comment and truncates the rest
# of the value silently. The same text is safe in a recipe line, which is where
# it used to live. (regex hit this first; it is worth the two lines.)
REQUIRE_PYTHON3 = if ! command -v python3 >/dev/null 2>&1; then \
		printf "\033[0;31m\n\#\#\# $@: python3 is missing \#\#\#\033[0m\n" >&2; \
		printf "\nThis gate is a python3 script. Without an interpreter it does not\n" >&2; \
		printf "check less - it checks nothing, and used to say so only by printing\n" >&2; \
		printf "\"skipped\" and exiting 0.\n\n" >&2; \
		printf "If this machine genuinely has no python3, drop the gate for the run,\n" >&2; \
		printf "so the choice is visible in the command:\n\n" >&2; \
		printf "  make test TEST_GATES='\$$(filter-out $@,\$$(ALL_TEST_GATES))'\n\n" >&2; \
		exit 1; \
	fi

# $1 is the directory, $2 the script that fetches it.
REQUIRE_DATA = if [ ! -d "$1" ]; then \
		printf "\033[0;31m\n\#\#\# $@: $1 is not here \#\#\#\033[0m\n" >&2; \
		printf "\nThis gate compares committed output against the data it was\n" >&2; \
		printf "generated from. Nothing under third_party/ is tracked, so a fresh\n" >&2; \
		printf "clone has none of it and this gate used to print \"skipped\" and exit\n" >&2; \
		printf "0 - which says the committed output is right, having read none of it.\n\n" >&2; \
		printf "Fetch it:\n\n  $2\n\n" >&2; \
		printf "Or drop the gate for the run, so the choice is in the command:\n\n" >&2; \
		printf "  make test TEST_GATES='\$$(filter-out $@,\$$(ALL_TEST_GATES))'\n\n" >&2; \
		exit 1; \
	fi

TEST_PAIRS := $(shell find tests -type f -name 'test*.cpp' -o -name 'test-*.cpp' 2>/dev/null | sort | while read f; do \
	if [ "$$f" = "tests/test.cpp" ]; then echo "$$f|testText"; \
	else echo "$$f|$$(basename "$$f" .cpp | sed 's/test-/test/g; s/test_/test/g; s/-\([a-z]\)/\U\1/g; s/_\([a-z]\)/\U\1/g; s/^test\([a-z]\)/test\U\1/')"; fi; done)
TEST_SOURCES := $(foreach pair,$(TEST_PAIRS),$(word 1,$(subst |, ,$(pair))))
TEST_NAMES := $(foreach pair,$(TEST_PAIRS),$(word 2,$(subst |, ,$(pair))))

# Generate list of test executables (no $(call test-name) - use precomputed TEST_NAMES)
TEST_EXECUTABLES := $(addprefix $(APP_DIR)/,$(addsuffix $(EXE_EXTENSION),$(TEST_NAMES)))

# ASan test executables
ASAN_TEST_EXECUTABLES := $(patsubst $(APP_DIR)/%,$(ASAN_APP_DIR)/%,$(TEST_EXECUTABLES))

# TSan test executables
TSAN_TEST_EXECUTABLES := $(patsubst $(APP_DIR)/%,$(TSAN_APP_DIR)/%,$(TEST_EXECUTABLES))

# Automatically collect all example .c files, one directory per module.  A new
# module's examples are picked up by adding it to EXAMPLE_MODULES; yaml was
# omitted here for a long time, so its examples were never compiled and nothing
# noticed when they stopped building.
EXAMPLE_MODULES := json csv yaml xml

JSON_EXAMPLE_SOURCES := $(shell find examples/json -type f -name '*.c' 2>/dev/null)
CSV_EXAMPLE_SOURCES := $(shell find examples/csv -type f -name '*.c' 2>/dev/null)
YAML_EXAMPLE_SOURCES := $(shell find examples/yaml -type f -name '*.c' 2>/dev/null)
XML_EXAMPLE_SOURCES := $(shell find examples/xml -type f -name '*.c' 2>/dev/null)
EXAMPLE_SOURCES := $(JSON_EXAMPLE_SOURCES) $(CSV_EXAMPLE_SOURCES) $(YAML_EXAMPLE_SOURCES) $(XML_EXAMPLE_SOURCES)

# Convert each example source file path to an executable path.
JSON_EXAMPLES := $(patsubst examples/json/%.c,$(APP_DIR)/examples/json/%$(EXE_EXTENSION),$(JSON_EXAMPLE_SOURCES))
CSV_EXAMPLES := $(patsubst examples/csv/%.c,$(APP_DIR)/examples/csv/%$(EXE_EXTENSION),$(CSV_EXAMPLE_SOURCES))
YAML_EXAMPLES := $(patsubst examples/yaml/%.c,$(APP_DIR)/examples/yaml/%$(EXE_EXTENSION),$(YAML_EXAMPLE_SOURCES))
XML_EXAMPLES := $(patsubst examples/xml/%.c,$(APP_DIR)/examples/xml/%$(EXE_EXTENSION),$(XML_EXAMPLE_SOURCES))
EXAMPLES := $(JSON_EXAMPLES) $(CSV_EXAMPLES) $(YAML_EXAMPLES) $(XML_EXAMPLES)


all: $(APP_DIR)/$(TARGET) $(APP_DIR)/$(STATIC_TARGET) ## Build the shared and static libraries

####################################################################
# Dependency Inclusion
####################################################################

# Explicit list of dependency files (no wildcard: same set on all platforms, faster make startup).
TEST_DEPFILES := $(addprefix $(APP_DIR)/,$(addsuffix .d,$(TEST_NAMES)))
# The ASan build needs these as much as the release build does.  Without them
# a header change rebuilds nothing under release-asan, and the stale objects
# disagree with the freshly built ones about struct layout - which shows up as
# an AddressSanitizer report in code that is correct, and can equally hide a
# report in code that is not.
ASAN_TEST_DEPFILES := $(addprefix $(ASAN_APP_DIR)/,$(addsuffix .d,$(TEST_NAMES)))
TSAN_TEST_DEPFILES := $(addprefix $(TSAN_APP_DIR)/,$(addsuffix .d,$(TEST_NAMES)))
DEPFILES := $(LIBOBJECTS:.o=.d) $(TEST_DEPFILES) \
	$(ASAN_LIBOBJECTS:.o=.d) $(ASAN_TEST_DEPFILES) \
	$(TSAN_LIBOBJECTS:.o=.d) $(TSAN_TEST_DEPFILES)
-include $(DEPFILES)


####################################################################
# Object Files
####################################################################

# Pattern rule for C source files: compile .c files to .o files, generating dependency files.
####################################################################
# Generated version header
####################################################################

LIBVER_GEN := $(GEN_DIR)/ghoti.io/$(PROJECT)/libver_gen.h
# EVERY rule that compiles a translation unit carries `| $(LIBVER_GEN)`, not
# just the release library's. Each one reaches this generated header -
# macros.h includes namespace.h includes libver.h includes libver_gen.h - so
# a rule without it works only on a tree where something else already
# generated the file. That is the worst shape a build defect takes: it passes
# for everyone who has built before and fails for everyone who has not, and
# under -j it is a race rather than a clean failure.
#
# The rule is that a recipe's prerequisites are what it reads, and copying a
# Makefile copies its defects. This is that: the release C rule had it and
# the ASan and fuzz rules did not. From a clean tree, asking for a single
# ASan object failed outright:
#
#     include/ghoti.io/text/libver.h:42:10: fatal error:
#     ghoti.io/text/libver_gen.h: No such file or directory
#
# The release C++ rule is corrected for the same reason even though src/
# holds no .cpp file today, so the trap is not left armed for whoever adds
# the first one.

# libver_gen.h is regenerated on every build and rewritten only when its content
# changes, so a variable given on the command line - make MAJOR_VERSION=2, or
# make BRANCH=-dev - takes effect. Keying the rule on the Makefile's timestamp
# alone left the previous token and version baked into the build, and nothing
# said so.
.PHONY: force-libver
force-libver:

$(LIBVER_GEN): force-libver
	@if [ -z "$(LIBVER_SYMBOL)" ]; then \
		printf "### LIBVER_SYMBOL is empty ###\n" >&2; \
		printf "Every exported symbol would lose its version namespace.\n" >&2; \
		exit 1; \
	fi
	@mkdir -p $(@D)
	@printf '%s\n' \
		'// Generated by the Makefile from BRANCH and the version numbers. Do not edit.' \
		'#ifndef GHOTI_IO_GTEXT_LIBVER_GEN_H' \
		'#define GHOTI_IO_GTEXT_LIBVER_GEN_H' \
		'' \
		'/** The symbol namespace for this build, from the Makefile'"'"'s BRANCH. */' \
		'#define GHOTIIO_TEXT_NAME $(LIBVER_SYMBOL)' \
		'' \
		'/** Human-readable version of this build. */' \
		'#define GHOTIIO_TEXT_VERSION "$(VERSION_STRING)"' \
		'' \
		'/** The same version as three integers. */' \
		'#define GHOTIIO_TEXT_VERSION_MAJOR $(MAJOR_VERSION)' \
		'#define GHOTIIO_TEXT_VERSION_MINOR $(VERSION_MINOR_ONLY)' \
		'#define GHOTIIO_TEXT_VERSION_PATCH $(VERSION_PATCH_ONLY)' \
		'' \
		'#endif // GHOTI_IO_GTEXT_LIBVER_GEN_H' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

$(OBJ_DIR)/%.o: src/%.c $(FLAGS_STAMP) | $(LIBVER_GEN)
	@printf "\n### Compiling $@ ###\n"
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) $(INCLUDE) -c $< -MMD -MP -MF $(@:.o=.d) -o $@

# Pattern rule for C++ source files (if any):
$(OBJ_DIR)/%.o: src/%.cpp $(FLAGS_STAMP) | $(LIBVER_GEN)
	@printf "\n### Compiling $@ ###\n"
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(INCLUDE) -c $< -MMD -MP -MF $(@:.o=.d) -o $@


####################################################################
# Shared Library
####################################################################

$(APP_DIR)/$(STATIC_TARGET): $(LIBOBJECTS)
	@printf "\n### Archiving Text Library ###\n"
	@mkdir -p $(@D)
	@rm -f $@
	ar rcs $@ $^

$(APP_DIR)/$(TARGET): \
		$(LIBOBJECTS)
	@printf "\n### Compiling Text Library ###\n"
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -shared -o $@ $^ $(LDFLAGS) $(OS_SPECIFIC_LIBRARY_NAME_FLAG)

ifeq ($(OS_NAME), Linux)
	@ln -f -s $(TARGET) $(APP_DIR)/$(SO_NAME)
	@ln -f -s $(SO_NAME) $(APP_DIR)/$(BASE_NAME)
endif

####################################################################
# Unit Tests
####################################################################

# Compile each test .cpp directly to executable. Fewer targets = faster make graph.
# Args: $1 = source path, $2 = executable name (from TEST_PAIRS).
define test-executable-rule
# The library is a normal prerequisite, not an order-only one.  The tests link
# $(STATIC_TARGET) with --whole-archive, so a change to the library has to
# relink them; behind `|` it did not, and `make test` would happily run last
# build's binaries against this build's sources.  That produces both phantom
# failures and, worse, phantom passes.
$(APP_DIR)/$2$(EXE_EXTENSION): \
		$1 \
		$(APP_DIR)/$(TARGET) $(APP_DIR)/$(STATIC_TARGET)
	@printf "\n### Compiling %s Test ###\n" "$2"
	@mkdir -p $$(@D)
	$$(CXX) $$(CXXFLAGS) $$(INCLUDE) -MMD -MP -MF $$(APP_DIR)/$2.d -o $$@ $$< $$(TEXTLIBRARY) $$(LDFLAGS) $$(TESTFLAGS)
endef

# Generate build rules from TEST_PAIRS (one pair = source|name)
$(foreach pair,$(TEST_PAIRS),$(eval $(call test-executable-rule,$(word 1,$(subst |, ,$(pair))),$(word 2,$(subst |, ,$(pair))))))

# tests/test-headers.c is C, and TEST_PAIRS above globs only test*.cpp and
# test-*.cpp - so this file had never been compiled, not once, since it was
# written.  That is why its YAML smoke functions were defined and never called
# from main(), and why it covered no CSV header at all: nothing was ever in a
# position to notice.
#
# It is kept as C rather than renamed to .cpp because every other test in this
# project is C++, and this is the only place a C consumer compiles against
# these headers.  It links the library but not gtest; success is exit 0.
#
# Appended to TEST_EXECUTABLES here, below the point where
# ASAN_TEST_EXECUTABLES is derived from it, so the ASan build does not try to
# apply the C++ test rule to a C source.
$(APP_DIR)/testHeaders$(EXE_EXTENSION): \
		tests/test-headers.c \
		$(APP_DIR)/$(TARGET) $(APP_DIR)/$(STATIC_TARGET)
	@printf "\n### Compiling testHeaders Test ###\n"
	@mkdir -p $(@D)
# -Werror=unused-function overrides the -Wno-error=unused-function in CFLAGS,
# which is set for reasons elsewhere in the tree.  Every smoke function here
# must be reachable from main(); a new one that nobody calls is the defect
# this file already had, so it is a build error here rather than a warning.
	$(CC) $(CFLAGS) -Werror=unused-function $(INCLUDE) -MMD -MP -MF $(APP_DIR)/testHeaders.d -o $@ $< $(TEXTLIBRARY) $(LDFLAGS)

TEST_EXECUTABLES += $(APP_DIR)/testHeaders$(EXE_EXTENSION)

####################################################################
# Examples
####################################################################

# $(TEXTLIBRARY) comes before $(LDFLAGS), as it does in the test rule.  These
# three rules had them the other way round, so -lghoti.io-cutil-0 was offered
# to the linker before the archive that references it and every example failed
# to link with an undefined reference to gcu_allocator_default.  Nothing
# noticed because `make examples` is not part of `make test`; it is a CI step
# now.

# Pattern rule for JSON example executables
# Links the archive, so it depends on the archive: naming only the shared
# library left nothing in the chain that builds the archive, so a clean tree
# could not build the examples at all.
$(APP_DIR)/examples/json/%$(EXE_EXTENSION): examples/json/%.c \
		$(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@printf "\n### Compiling Example: $* ###\n"
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INCLUDE) -o $@ $< $(TEXTLIBRARY) $(LDFLAGS)

# Pattern rule for CSV example executables
# Links the archive, so it depends on the archive: naming only the shared
# library left nothing in the chain that builds the archive, so a clean tree
# could not build the examples at all.
$(APP_DIR)/examples/csv/%$(EXE_EXTENSION): examples/csv/%.c \
		$(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@printf "\n### Compiling Example: $* ###\n"
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INCLUDE) -o $@ $< $(TEXTLIBRARY) $(LDFLAGS)

# Pattern rule for YAML example executables
# Links the archive, so it depends on the archive: naming only the shared
# library left nothing in the chain that builds the archive, so a clean tree
# could not build the examples at all.
$(APP_DIR)/examples/yaml/%$(EXE_EXTENSION): examples/yaml/%.c \
		$(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@printf "\n### Compiling Example: $* ###\n"
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INCLUDE) -o $@ $< $(TEXTLIBRARY) $(LDFLAGS)

# Pattern rule for XML examples
$(APP_DIR)/examples/xml/%$(EXE_EXTENSION): examples/xml/%.c \
		$(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@printf "\n### Compiling Example: $* ###\n"
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INCLUDE) -o $@ $< $(TEXTLIBRARY) $(LDFLAGS)

####################################################################
# Sanitizer Builds (ASan + UBSan)
####################################################################

# Compile flags for ASan builds (include UBSan for comprehensive checking)
# ASAN_UBSAN_FLAGS comes after $(CFLAGS) and carries its own -O1, so that is
# the level the sanitizer build uses whatever OPT_CFLAGS says.  See the note
# there for why it is pinned rather than inherited.
ASAN_CFLAGS := $(CFLAGS) $(ASAN_UBSAN_FLAGS) -DGTEXT_BUILD -DGTEXT_TEST_BUILD
ASAN_CXXFLAGS := $(CXXFLAGS) $(ASAN_UBSAN_FLAGS)
ASAN_LDFLAGS := $(LDFLAGS) $(ASAN_UBSAN_FLAGS)
ASAN_TEXTLIBRARY := -L $(ASAN_APP_DIR) -l$(SUITE)-$(PROJECT)$(BRANCH)-asan

# Add PIC on Linux
ifeq ($(UNAME_S), Linux)
	ASAN_CFLAGS += -fPIC
endif

# Pattern rule for ASan-instrumented C object files
$(ASAN_OBJ_DIR)/%.o: src/%.c $(ASAN_FLAGS_STAMP) | $(LIBVER_GEN)
	@printf "\n### Compiling (ASan+UBSan instrumented): $< ###\n"
	@mkdir -p $(@D)
	$(CC) $(ASAN_CFLAGS) $(INCLUDE) -c $< -MMD -MP -MF $(@:.o=.d) -o $@

# ASan-instrumented shared library
# The soname has to name this file, not the release library's.  Using
# OS_SPECIFIC_LIBRARY_NAME_FLAG here stamped the instrumented library with the
# release soname, so every ASan test binary recorded a dependency on
# libghoti.io-text-0.so.0 - which is not what this file is called and is not in
# ASAN_APP_DIR.  `make test-asan` died at the first test with "error while
# loading shared libraries" before running anything.
$(ASAN_APP_DIR)/$(ASAN_TARGET): $(ASAN_LIBOBJECTS)
	@printf "\n### Compiling ASan+UBSan-instrumented Shared Library ###\n"
	@mkdir -p $(@D)
	$(CXX) $(ASAN_CXXFLAGS) -shared -o $@ $^ $(ASAN_LDFLAGS) $(ASAN_LIBRARY_NAME_FLAG)

# Pattern rule for ASan test executables - uses same TEST_PAIRS
define asan-test-executable-rule
# Same reasoning as the release rule: a normal prerequisite, so a library
# change relinks the ASan binaries.
$(ASAN_APP_DIR)/$2$(EXE_EXTENSION): \
		$1 \
		$(ASAN_APP_DIR)/$(ASAN_TARGET)
	@printf "\n### Compiling ASan+UBSan %s Test ###\n" "$2"
	@mkdir -p $$(@D)
	$$(CXX) $$(ASAN_CXXFLAGS) $$(INCLUDE) -MMD -MP -MF $$(ASAN_APP_DIR)/$2.d -o $$@ $$< $$(ASAN_LDFLAGS) $$(TESTFLAGS) $$(ASAN_APP_DIR)/$$(ASAN_TARGET)
endef

# Generate ASAN build rules from TEST_PAIRS
$(foreach pair,$(TEST_PAIRS),$(eval $(call asan-test-executable-rule,$(word 1,$(subst |, ,$(pair))),$(word 2,$(subst |, ,$(pair))))))

####################################################################
# ThreadSanitizer Build
####################################################################

TSAN_CFLAGS := $(CFLAGS) $(TSAN_FLAGS) -DGTEXT_BUILD -DGTEXT_TEST_BUILD
TSAN_CXXFLAGS := $(CXXFLAGS) $(TSAN_FLAGS)
TSAN_LDFLAGS := $(LDFLAGS) $(TSAN_FLAGS)

ifeq ($(UNAME_S), Linux)
	TSAN_CFLAGS += -fPIC
endif

$(TSAN_OBJ_DIR)/%.o: src/%.c $(TSAN_FLAGS_STAMP) | $(LIBVER_GEN)
	@printf "\n### Compiling (TSan instrumented): $< ###\n"
	@mkdir -p $(@D)
	$(CC) $(TSAN_CFLAGS) $(INCLUDE) -c $< -MMD -MP -MF $(@:.o=.d) -o $@

# Same soname reasoning as the ASan library: it names this file, because this
# file is never installed and is only ever loaded out of the build tree.
$(TSAN_APP_DIR)/$(TSAN_TARGET): $(TSAN_LIBOBJECTS)
	@printf "\n### Compiling TSan-instrumented Shared Library ###\n"
	@mkdir -p $(@D)
	$(CXX) $(TSAN_CXXFLAGS) -shared -o $@ $^ $(TSAN_LDFLAGS) $(TSAN_LIBRARY_NAME_FLAG)

define tsan-test-executable-rule
$(TSAN_APP_DIR)/$2$(EXE_EXTENSION): \
		$1 \
		$(TSAN_APP_DIR)/$(TSAN_TARGET)
	@printf "\n### Compiling TSan %s Test ###\n" "$2"
	@mkdir -p $$(@D)
	$$(CXX) $$(TSAN_CXXFLAGS) $$(INCLUDE) -MMD -MP -MF $$(TSAN_APP_DIR)/$2.d -o $$@ $$< $$(TSAN_LDFLAGS) $$(TESTFLAGS) $$(TSAN_APP_DIR)/$$(TSAN_TARGET)
endef

$(foreach pair,$(TEST_PAIRS),$(eval $(call tsan-test-executable-rule,$(word 1,$(subst |, ,$(pair))),$(word 2,$(subst |, ,$(pair))))))

####################################################################
# Commands
####################################################################

# General commands
.PHONY: conformance-css-cssom conformance-css-selector-queries conformance-css-selectors conformance-css-conditions conformance-css-atrules conformance-css-values conformance-css-property conformance-css-variables conformance-css-mixins conformance-css-computed check-xhtml-test-data clean cloc docs docs-pdf examples help coverage conformance conformance-ini-desktop-entry conformance-ini-editorconfig conformance-ini-systemd conformance-ini-configparser conformance-ini-win32 conformance-roundtrip conformance-fastpath conformance-json conformance-json-to-toml conformance-csv conformance-xml conformance-html-tokenizer conformance-html-tree conformance-html-encoding conformance-html-tree-asan conformance-html-serializer conformance-html-serializer-asan conformance-css-syntax conformance-json-schema conformance-json-schema-all conformance-jsonpath conformance-toml conformance-toml-next conformance-all fuzz fuzz-clean check-symbols check-allocators check-allocator-callees check-windows-cross check-headers check-idna-tables check-html-tables check-foreign-tables check-conformance-vectors check-idna-oracle check-nfc-oracle check-ucd-pin check-metaschema check-oracle-env check-fuzz-harnesses check-nfc-oracle-strict check-toml-oracle check-toml-1-1-oracle check-ini-oracle check-ini-git-oracle check-ini-editorconfig-oracle check-ini-systemd-oracle check-ini-configparser-oracle check-ini-win32-oracle check-ini-win32-encoding-oracle check-ini-win32-authored-oracle check-xml-oracle check-html-oracle check-css-oracle check-css-property-oracle check-css-style-oracle check-css-sheet-oracle check-css-cond-oracle check-css-rule-oracle check-css-ruleops-oracle check-css-cssom-oracle check-css-page-oracle check-css-script-plants check-cssom-eval check-html-serialize-oracle check-html-sniff-oracle check-html-pipeline-oracle check-encoding-oracle check-encoding-transcription check-fuzz-plant-anchors check-fuzz-seed-generators check-plant-anchors check-xml-fuzz-plants check-html-fuzz-plants check-css-fuzz-plants check-css-grammar-plants check-css-numbers check-css-libm check-css-tables check-css-package check-css-grammars check-css-depth check-css-compute check-css-typed check-css-color check-css-color-plants check-css-animation-plants check-css-transition-plants check-css-function-plants check-css-color-cross check-css-presentation check-css-selectors check-css-selector-plants check-css-conditions check-css-condition-plants check-css-atrule-plants check-css-atrules check-css-table-objects check-css-registry-controls check-encoding-fuzz-plants check-markup-fuzz-plants check-encoding-unit-plants check-ini-sweep-plants check-encoding-tables check-html-quadratic check-html-quadratic-plants check-html-quadratic-instructions oracle-images oracle-version oracle-clean
# Release build commands
.PHONY: all install test test-quiet test-valgrind test-valgrind-quiet test-watch uninstall watch
# Debug build commands
.PHONY: all-debug install-debug test-debug test-watch-debug uninstall-debug watch-debug
# Sanitizer commands
.PHONY: test-asan test-asan-quiet test-ubsan test-tsan test-tsan-quiet check-tsan-plants sanitizer-help


watch: ## Watch the file directory for changes and compile the target
	@while true; do \
		make --no-print-directory all; \
		printf "\033[0;32m\n"; \
		printf "#########################\n"; \
		printf "# Waiting for changes.. #\n"; \
		printf "#########################\n"; \
		printf "\033[0m\n"; \
		inotifywait -qr -e modify -e create -e delete -e move src include tests Makefile --exclude '/\.'; \
		done

test-watch: ## Watch the file directory for changes and run the unit tests
	@while true; do \
		make --no-print-directory all; \
		make --no-print-directory test; \
		printf "\033[0;32m\n"; \
		printf "#########################\n"; \
		printf "# Waiting for changes.. #\n"; \
		printf "#########################\n"; \
		printf "\033[0m\n"; \
		inotifywait -qr -e modify -e create -e delete -e move src include tests Makefile --exclude '/\.'; \
		done

examples: ## Build all JSON, CSV, YAML and XML examples
examples: $(APP_DIR)/$(TARGET) $(EXAMPLES)
	@printf "\033[0;32m\n"
	@printf "############################\n"
	@printf "### Examples built       ###\n"
	@printf "############################\n"
	@printf "\033[0m\n"
	@printf "JSON examples are available in: $(APP_DIR)/examples/json/\n"
	@printf "CSV examples are available in: $(APP_DIR)/examples/csv/\n"
	@printf "YAML examples are available in: $(APP_DIR)/examples/yaml/\n"
	@printf "XML examples are available in: $(APP_DIR)/examples/xml/\n"
	@printf "\n"
	@printf "\033[0;33mTo run examples:\033[0m\n"
ifeq ($(OS_NAME), Linux)
	@printf "  Linux: Set LD_LIBRARY_PATH to include the library directory:\n"
	@printf "    export LD_LIBRARY_PATH=\"$(APP_DIR):$$LD_LIBRARY_PATH\"\n"
	@printf "    $(APP_DIR)/examples/json/json_basic\n"
	@printf "    $(APP_DIR)/examples/csv/csv_basic\n"
else ifeq ($(OS_NAME), Mac)
	@printf "  macOS: Set DYLD_LIBRARY_PATH to include the library directory:\n"
	@printf "    export DYLD_LIBRARY_PATH=\"$(APP_DIR):$$DYLD_LIBRARY_PATH\"\n"
	@printf "    $(APP_DIR)/examples/json/json_basic\n"
	@printf "    $(APP_DIR)/examples/csv/csv_basic\n"
else ifeq ($(OS_NAME), Windows)
	@printf "  Windows (MSYS2): The DLL must be in the same directory or in PATH.\n"
	@printf "  Option 1 - Run from the library directory:\n"
	@printf "    cd $(APP_DIR)\n"
	@printf "    ./examples/json/json_basic$(EXE_EXTENSION)\n"
	@printf "    ./examples/csv/csv_basic$(EXE_EXTENSION)\n"
	@printf "  Option 2 - Add library directory to PATH:\n"
	@printf "    export PATH=\"$(APP_DIR):$$PATH\"\n"
	@printf "    $(APP_DIR)/examples/json/json_basic$(EXE_EXTENSION)\n"
	@printf "    $(APP_DIR)/examples/csv/csv_basic$(EXE_EXTENSION)\n"
	@printf "  Option 3 - Copy DLL to example directories:\n"
	@printf "    cp $(APP_DIR)/$(TARGET) $(APP_DIR)/examples/json/\n"
	@printf "    cp $(APP_DIR)/$(TARGET) $(APP_DIR)/examples/csv/\n"
	@printf "    Then run: $(APP_DIR)/examples/json/json_basic$(EXE_EXTENSION)\n"
endif
	@printf "\n"


####################################################################
# Symbol namespace check
####################################################################

# Files whose allocations must all go through GTEXT_Allocator.  A file is
# added here when it has been converted; the check then keeps it converted.
# The list is the contract behind the "allocator" field in the parse options:
# without it, one raw malloc() added later would silently reintroduce the
# bypass the option exists to remove.
# src/allocator.c is deliberately absent: it is the default allocator, so the
# C library calls in it are the implementation rather than a bypass.
ALLOCATOR_CLEAN_SOURCES := \
	src/json/json_dom.c \
	src/json/json_writer.c \
	src/json/json_pointer.c \
	src/json/json_patch.c \
	src/json/json_schema.c \
	src/json/json_uri.c \
	src/json/json_stream.c \
	src/json/json_stream_buffer.c \
	src/json/json_utils.c \
	src/json/json_lexer.c \
	src/json/json_number.c \
	src/json/json_error.c \
	src/json/json_parser.c \
	src/csv/csv_pull_reader.c \
	src/csv/csv_sniff.c \
	src/csv/csv_error.c \
	src/csv/csv_writer.c \
	src/csv/csv_stream.c \
	src/csv/csv_stream_buffer.c \
	src/csv/csv_table.c \
	src/json/json_path.c \
	src/json/json_pull_reader.c \
	src/allocator.c \
	src/text_file_io.c \
	src/text_number.c \
	src/idna/nfc_utf8.c \
	src/yaml/json_to_yaml.c \
	src/yaml/reader.c \
	src/yaml/scanner.c \
	src/yaml/stream.c \
	src/yaml/utf8.c \
	src/yaml/yaml_arena.c \
	src/yaml/yaml_writer.c \
	src/yaml/yaml_context.c \
	src/yaml/yaml_dom.c \
	src/yaml/yaml_node_set.c \
	src/yaml/yaml_parser.c \
	src/yaml/yaml_pull_reader.c \
	src/yaml/yaml_resolve.c \
	src/yaml/yaml_to_json.c \
	src/yaml/yaml_validate.c \
	src/toml/toml_dom.c \
	src/toml/toml_lexer.c \
	src/toml/toml_parser.c \
	src/toml/toml_file_io.c \
	src/toml/toml_json.c \
	src/toml/toml_writer.c \
	src/ini/ini_core.c \
	src/ini/ini_dom.c \
	src/ini/ini_encoding.c \
	src/ini/ini_parser.c \
	src/ini/ini_value.c \
	src/ini/ini_writer.c \
	src/ini/ini_file_io.c \
	src/encoding/encoding_cjk.c \
	src/encoding/encoding_core.c \
	src/encoding/encoding_decode.c \
	src/encoding/encoding_encode.c \
	src/css/css_anb.c \
	src/css/css_atrule.c \
	src/css/css_page.c \
	src/css/css_font_rules.c \
	src/css/css_counter_style.c \
	src/css/css_keyframes.c \
	src/css/css_animation.c \
	src/css/css_anim_timing.c \
	src/css/css_anim_interp.c \
	src/css/css_anim_transform.c \
	src/css/css_anim_list.c \
	src/css/css_anim_sample.c \
	src/css/css_transition.c \
	src/animation/timing.c \
	src/animation/animation.c \
	src/animation/events.c \
	src/animation/css_animations.c \
	src/animation/world.c \
	src/css/css_atrule_set.c \
	src/css/css_at_property.c \
	src/css/css_custom_function.c \
	src/css/css_block.c \
	src/css/cssom_computed.c \
	src/css/cssom_core.c \
	src/css/cssom_events.c \
	src/css/cssom_feature_map.c \
	src/css/cssom_markup.c \
	src/css/cssom_decl.c \
	src/css/cssom_index.c \
	src/css/cssom_mql.c \
	src/css/cssom_scope.c \
	src/css/cssom_decl_idl.c \
	src/css/cssom_inline.c \
	src/css/cssom_dump.c \
	src/css/cssom_object.c \
	src/css/cssom_parse.c \
	src/css/cssom_resolved.c \
	src/css/cssom_rule.c \
	src/css/cssom_rule_kinds.c \
	src/css/cssom_insert.c \
	src/css/cssom_ns.c \
	src/css/cssom_rule_list.c \
	src/css/cssom_rule_serialize.c \
	src/css/cssom_sheet.c \
	src/css/cssom_snapshot.c \
	src/css/cssom_util.c \
	src/css/css_tree_copy.c \
	src/css/css_cascade.c \
	src/css/css_color.c \
	src/css/css_color_names.c \
	src/css/css_color_serialize.c \
	src/css/css_color_space.c \
	src/css/css_color_compute.c \
	src/css/css_compute.c \
	src/css/css_compute_algo.c \
	src/css/css_compute_units.c \
	src/css/css_compute_value.c \
	src/css/css_computed_shorthand.c \
	src/css/css_core.c \
	src/css/css_cmap.c \
	src/css/css_creg.c \
	src/css/css_dump.c \
	src/css/css_custom.c \
	src/css/css_easing.c \
	src/css/css_element.c \
	src/css/css_function.c \
	src/css/css_grammar_link.c \
	src/css/css_grammar_match.c \
	src/css/css_grammar_parse.c \
	src/css/css_grid_text.c \
	src/css/css_image.c \
	src/css/css_conditions.c \
	src/css/css_container.c \
	src/css/css_container_style.c \
	src/css/css_style_range.c \
	src/css/css_layer.c \
	src/css/css_markup.c \
	src/css/css_match.c \
	src/css/css_match_bloom.c \
	src/css/css_match_has.c \
	src/css/css_match_lang.c \
	src/css/css_match_memo.c \
	src/css/css_match_nth.c \
	src/css/css_logical.c \
	src/css/css_math.c \
	src/css/css_media_eval.c \
	src/css/css_media_parse.c \
	src/css/css_media_serialize.c \
	src/css/css_math_serialize.c \
	src/css/css_math_simplify.c \
	src/css/css_parser.c \
	src/css/css_presentation.c \
	src/css/css_presentation_table.c \
	src/css/css_property.c \
	src/css/css_pseudo_apply.c \
	src/css/css_registry.c \
	src/css/css_rule_index.c \
	src/css/css_sheet.c \
	src/css/css_supports.c \
	src/css/css_revert.c \
	src/css/css_selector_parse.c \
	src/css/css_selector_serialize.c \
	src/css/css_selector_specificity.c \
	src/css/css_rope.c \
	src/css/css_serialize.c \
	src/css/css_shape.c \
	src/css/css_shape_compute.c \
	src/css/css_shorthand.c \
	src/css/css_shorthand_serialize.c \
	src/css/css_style.c \
	src/css/css_substitute.c \
	src/css/css_substitution.c \
	src/css/css_syntax_string.c \
	src/css/css_tokenizer.c \
	src/css/css_transform.c \
	src/css/css_units.c \
	src/css/css_value.c \
	src/css/css_value_serialize.c \
	src/css/css_vbuild.c \
	src/css/tables/css_tables_atrules.c \
	src/css/css_color_tables.c \
	src/css/tables/css_tables_compute.c \
	src/css/tables/css_tables_misc.c \
	src/css/tables/css_tables_pool.c \
	src/css/tables/css_tables_props.c \
	src/css/tables/css_tables_types.c \
	src/html/html_api.c \
	src/html/html_charref.c \
	src/html/html_core.c \
	src/html/html_file_io.c \
	src/html/html_serialize.c \
	src/html/html_sniff.c \
	src/html/html_tokenizer.c \
	src/html/html_tokenizer_errors.c \
	src/html/html_tree.c \
	src/html/html_tree_foreign.c \
	src/html/html_tree_fragment.c \
	src/html/html_tree_modes.c \
	src/markup/markup_check.c \
	src/markup/markup_core.c \
	src/markup/markup_escape.c \
	src/markup/markup_html.c \
	src/markup/markup_query.c \
	src/markup/markup_support.c \
	src/markup/markup_tree.c \
	src/markup/markup_walk.c \
	src/xml/xml_core.c \
	src/xml/xml_doctype.c \
	src/xml/xml_encoding.c \
	src/xml/xml_file_io.c \
	src/xml/xml_lexer.c \
	src/xml/xml_namespace.c \
	src/xml/xml_parser.c \
	src/xml/xml_reader.c \
	src/xml/xml_source.c \
	src/xml/xml_stream.c \
	src/xml/xml_writer.c

check-allocator-callees: ## Fail if a converted file calls into an unconverted one that allocates
	@python3 tools/check-allocator-callees.py

# Deliberately outside TEST_GATES, like every gate here that needs something
# this machine may not have. It wants podman and a mingw image, and a gate that
# cannot run on a fresh clone has no business failing `make test`.
#
# It is still a gate and not a report: the library had never been compiled off
# Linux before it existed - five CI jobs, all ubuntu-latest - and the four
# preprocessor conditionals it reaches decide what every exported symbol is
# declared as. A `#if` arm nobody compiles is not small, it is unparsed.
check-windows-cross: ## Compile every source for Windows with mingw-w64
	@tools/cross-windows.sh; \
	status=$$?; \
	if [ $$status -eq 77 ]; then \
		printf "check-windows-cross: skipped (no host mingw-w64, and no container engine or image)\n"; \
		exit 0; \
	fi; \
	exit $$status

check-allocators: ## Fail if a converted file allocates without the allocator
	@raw=$$(grep -nE '(^|[^_[:alnum:]])(malloc|calloc|realloc|free|strdup|strndup)[[:space:]]*\(' \
		$(ALLOCATOR_CLEAN_SOURCES) /dev/null \
		| grep -v 'gtext_allocator_' \
		| grep -v 'allocator-exempt' \
		| grep -vE ':[0-9]+:[[:space:]]*(\*|//|/\*)' || true); \
	if [ -n "$$raw" ]; then \
		printf "\033[0;31m\n### Raw allocation in a file that must use GTEXT_Allocator ###\033[0m\n" >&2; \
		printf "%s\n" "$$raw" >&2; \
		printf "\nGTEXT_JSON_Parse_Options::allocator promises that a caller-supplied\n" >&2; \
		printf "allocator sees every allocation the parse makes. A direct malloc() or\n" >&2; \
		printf "free() here breaks that promise silently - the caller cannot detect it,\n" >&2; \
		printf "and a free() through the wrong allocator corrupts the heap.\n" >&2; \
		printf "Use gtext_allocator_malloc()/_calloc()/_realloc()/_free().\n" >&2; \
		printf "strdup() counts: it allocates from the C library, and the free\n" >&2; \
		printf "beside it will not. Fifteen of them hid here once.\n" >&2; \
		exit 1; \
	fi
	@printf "\033[0;32mEvery allocation in the converted files goes through GTEXT_Allocator.\033[0m\n"

check-headers: ## Fail if any installed header is not self-contained
check-headers: | $(LIBVER_GEN)
# (the headers it compiles include the generated libver_gen.h: without the prerequisite a fresh tree built with -j runs the gate before the file exists)
# `make install` copies include/ghoti.io wholesale, so every header under
# include/ ships whether or not anything includes it.  Globbing that directory
# is therefore the authoritative list, and the reason this is a gate rather
# than a test file: tests/test-headers.c was a hand-maintained list of fifteen
# includes, which covered no CSV header at all and did not notice that
# json/json.h had been dead since the great rename.  A list someone has to
# remember to extend is a list that silently stops matching the tree.
#
# Each header is compiled alone, so it must include what it uses; twice, so a
# broken or duplicated include guard shows up as a redefinition; and once as
# C++, because every test in this project is C++ and a header that forgets
# `extern "C"` links against nothing.
#
# The list is every header `install` copies, which is not the same as every
# header under include/.  It globbed include/ alone and so checked 25 of the
# 26 headers that ship: libver_gen.h is generated into $(GEN_DIR) and installed
# from there, so the one header whose content is produced by the build rather
# than written by hand was the one nothing verified.  Same shape as the gate
# itself is for - a hand-kept list that silently stops matching - one level up,
# in a list kept by a glob rather than by a person.
	@mkdir -p $(BUILD_DIR)
	@fail=0; checked=0; \
	for h in $$( { find include -name '*.h' | sed 's|^include/||'; \
			find $(GEN_DIR) -name '*.h' 2>/dev/null \
				| sed 's|^$(GEN_DIR)/||'; } | sort -u); do \
		checked=$$((checked + 1)); \
		printf '#include <%s>\n#include <%s>\nint main(void) { return 0; }\n' "$$h" "$$h" \
			> $(BUILD_DIR)/hdrcheck.c; \
		if ! $(CC) $(CFLAGS) -I include -I $(GEN_DIR) $(CUTIL_CFLAGS) $(CHRON_CFLAGS) \
				-c -o /dev/null $(BUILD_DIR)/hdrcheck.c 2> $(BUILD_DIR)/hdrcheck.log; then \
			printf "\033[0;31m\n### %s is not self-contained (C) ###\033[0m\n" "$$h" >&2; \
			sed 's/^/    /' $(BUILD_DIR)/hdrcheck.log >&2; \
			fail=1; \
		fi; \
		cp $(BUILD_DIR)/hdrcheck.c $(BUILD_DIR)/hdrcheck.cpp; \
		if ! $(CXX) $(CXXFLAGS) -I include -I $(GEN_DIR) $(CUTIL_CFLAGS) $(CHRON_CFLAGS) \
				-c -o /dev/null $(BUILD_DIR)/hdrcheck.cpp 2> $(BUILD_DIR)/hdrcheck.log; then \
			printf "\033[0;31m\n### %s is not self-contained (C++) ###\033[0m\n" "$$h" >&2; \
			sed 's/^/    /' $(BUILD_DIR)/hdrcheck.log >&2; \
			fail=1; \
		fi; \
	done; \
	rm -f $(BUILD_DIR)/hdrcheck.c $(BUILD_DIR)/hdrcheck.cpp $(BUILD_DIR)/hdrcheck.log; \
	if [ "$$fail" -ne 0 ]; then \
		printf "\nA header that does not compile alone works only for callers who\n" >&2; \
		printf "happen to have included its dependencies first.\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mAll %s installed headers compile standalone, twice, as C and C++.\033[0m\n" "$$checked"

check-symbols: ## Fail if any exported symbol lacks the version namespace
check-symbols: $(APP_DIR)/$(TARGET)
ifeq ($(OS_NAME), Linux)
	@leaked=$$(nm -D --defined-only $(APP_DIR)/$(TARGET) \
		| awk '$$2 ~ /^[TDBR]$$/ {print $$3}' \
		| grep -v '^$(LIBVER_SYMBOL)_' | grep -v '^_' || true); \
	if [ -n "$$leaked" ]; then \
		printf "\033[0;31m\n### Exported symbols missing the $(LIBVER_SYMBOL)_ namespace ###\033[0m\n" >&2; \
		printf "%s\n" "$$leaked" >&2; \
		printf "\nEach needs a '#define <name> GHOTIIO_TEXT(<name>)' line in the header\n" >&2; \
		printf "that declares it, in include/ghoti.io/text/namespace.h.\n" >&2; \
		exit 1; \
	fi
	@unexported=$$(find include -name '*.h' -exec awk '/^#if DOXYGEN/{d=1} d==0 && /^[a-z_][A-Za-z0-9_ ]*\**[[:space:]]*gtext_[a-z0-9_]+[[:space:]]*\(/{print FILENAME": "$$0} /^#endif/{d=0}' {} + \
		| grep -vE 'typedef|static inline' || true); \
	if [ -n "$$unexported" ]; then \
		printf "\033[0;31m\n### Public declarations without GTEXT_API ###\033[0m\n" >&2; \
		printf "%s\n" "$$unexported" >&2; \
		printf "\nThese are hidden in the shared library. The tests link the archive and\n" >&2; \
		printf "would not notice; a consumer gets an undefined reference.\n" >&2; \
		exit 1; \
	fi
	@decl=$$(mktemp); exp=$$(mktemp); \
	grep -rhoE 'GTEXT_API[[:space:]]+[A-Za-z_][A-Za-z0-9_ ]*\**[[:space:]]*\**gtext_[a-z0-9_]+[[:space:]]*\(' include/ \
		| grep -oE 'gtext_[a-z0-9_]+' | sort -u > $$decl; \
	nm -D --defined-only $(APP_DIR)/$(TARGET) \
		| awk '$$2 ~ /^[TDBR]$$/ {print $$3}' \
		| sed 's/^$(LIBVER_SYMBOL)_//' | sort -u > $$exp; \
	missing=$$(comm -23 $$decl $$exp); \
	rm -f $$decl $$exp; \
	if [ -n "$$missing" ]; then \
		printf "\033[0;31m\n### Declared GTEXT_API but not in the shared library ###\033[0m\n" >&2; \
		printf "%s\n" "$$missing" >&2; \
		printf "\nThe header promises these and the shared library does not have them,\n" >&2; \
		printf "so a consumer linking it gets an undefined reference for an API we\n" >&2; \
		printf "document. Usually the definition in src/ is missing the GTEXT_API its\n" >&2; \
		printf "declaration has. The check above reads the header, which is one half;\n" >&2; \
		printf "this one reads the library, which is what a consumer actually links.\n" >&2; \
		exit 1; \
	fi
	@split=$$(nm -D --undefined-only $(APP_DIR)/$(TARGET) \
		| awk '{print $$2}' | grep '^$(LIBVER_SYMBOL)_' || true); \
	if [ -n "$$split" ]; then \
		printf "\033[0;31m\n### Renamed but undefined - a split symbol ###\033[0m\n" >&2; \
		printf "%s\n" "$$split" >&2; \
		printf "\nA translation unit referenced the namespaced name while the one that\n" >&2; \
		printf "defines it did not see the rename - usually an internal header that\n" >&2; \
		printf "declares or defines something without including macros.h first.\n" >&2; \
		exit 1; \
	fi
	@nomacros=$$(find include src -name '*.h' \
		! -name 'libver.h' ! -name 'libver_gen.h' ! -name 'namespace.h' ! -name 'macros.h' \
		-exec grep -L '#include <ghoti.io/text/macros.h>' {} + || true); \
	if [ -n "$$nomacros" ]; then \
		printf "\033[0;31m\n### Headers that do not include macros.h ###\033[0m\n" >&2; \
		printf "%s\n" "$$nomacros" >&2; \
		printf "\nEvery header must include <ghoti.io/text/macros.h> before it declares\n" >&2; \
		printf "anything, so that the renames in namespace.h are already in effect. A\n" >&2; \
		printf "header that skips it can name a type before that type has been renamed,\n" >&2; \
		printf "producing two different types under one spelling.\n" >&2; \
		exit 1; \
	fi
	@badguards=$$(find include src -name '*.h' -exec awk 'FNR==1{d=0} !d && /^#ifndef/{print $$2; d=1}' {} + \
		| awk '$$1 !~ /^GHOTI_IO_GTEXT_/ {print $$1}' || true); \
	if [ -n "$$badguards" ]; then \
		printf "\033[0;31m\n### Include guards with the wrong prefix ###\033[0m\n" >&2; \
		printf "%s\n" "$$badguards" >&2; \
		printf "\nGuards mirror the path: GHOTI_IO_GTEXT_<PATH>_H. A guard without the\n" >&2; \
		printf "library token is one rename away from colliding with another library's.\n" >&2; \
		exit 1; \
	fi
	@dupguards=$$(find include src -name '*.h' -exec awk 'FNR==1{d=0} !d && /^#ifndef/{print $$2; d=1}' {} + \
		| sort | uniq -d || true); \
	if [ -n "$$dupguards" ]; then \
		printf "\033[0;31m\n### Headers sharing an include guard ###\033[0m\n" >&2; \
		printf "%s\n" "$$dupguards" >&2; \
		printf "\nTwo headers with one guard means whichever is included second is\n" >&2; \
		printf "silently empty. Guards mirror the path: GHOTI_IO_GTEXT_<PATH>_H.\n" >&2; \
		exit 1; \
	fi
	@printf "\033[0;32mEvery exported symbol carries the $(LIBVER_SYMBOL)_ namespace.\033[0m\n"
	@printf "\033[0;32mEvery public declaration carries GTEXT_API.\033[0m\n"
	@printf "\033[0;32mEvery GTEXT_API declaration is in the shared library.\033[0m\n"
	@printf "\033[0;32mEvery header includes macros.h.\033[0m\n"
	@printf "\033[0;32mEvery include guard is unique and correctly prefixed.\033[0m\n"
else
	@printf "check-symbols: skipped (Linux only)\n"
endif

check-fuzz-harnesses: ## Fail if a fuzz harness no longer compiles
check-fuzz-harnesses: | $(LIBVER_GEN)
# (as check-headers: the harnesses include the library's headers, so the generated one is a prerequisite)
# **A harness that does not compile is a gate that cannot run, and it reads exactly
# like a gate that ran and found nothing.** Nothing else here builds tests/fuzz/:
# `make test` does not, `conformance-all` does not, and neither does any check-*
# target - so a change to a harness went through 3,061 tests, ASan, seven oracles and
# five gates and was committed with three uses of an undeclared identifier in it. It
# was caught by shipping the tree to a machine whose first step is building the
# harnesses, which is the third time a fresh machine has been this suite's gate.
#
# **-fsyntax-only, not a link.** The defect this exists for is a compile error, and
# building all seven with coverage, ASan and UBSan takes about a minute where parsing
# them takes about a second. A gate cheap enough to be in `make test` catches this on
# the commit that causes it; one that costs a minute gets moved out of the way.
#
# Skips when clang is absent, and that is the right way round by this file's own rule:
# the property is "does clang accept this file", which cannot exist without clang. A
# harness that fails to compile is still wrong on a machine with no clang, but nothing
# there can see it - unlike the four gates above, whose subject is a table that is
# wrong whether or not python3 is installed.
# The clang check is made **in the recipe and not with ifeq**, because FUZZ_CC_OK is
# defined some four hundred lines below this rule: `ifeq ($(FUZZ_CC_OK),)` is evaluated
# while make reads the file, so it saw an empty value and this gate skipped on a machine
# that has clang and had just built all seven harnesses with it. A gate that skips when
# it could run is the failure this file has most of its comments about, and it reached
# that state through variable ordering rather than through logic.
	@if ! command -v $(FUZZ_CXX) > /dev/null 2>&1; then \
		printf "check-fuzz-harnesses: skipped (no $(FUZZ_CXX); the harnesses are not parsed)\n"; \
		exit 0; \
	fi; \
	bad=""; mkdir -p $(BUILD_DIR); \
	for h in tests/fuzz/*.cpp; do \
		$(FUZZ_CXX) -fsyntax-only -std=c++20 -w $(INCLUDE) "$$h" 2> $(BUILD_DIR)/.fuzz-syntax.log \
			|| { bad="$$bad $$h"; cat $(BUILD_DIR)/.fuzz-syntax.log >&2; }; \
	done; \
	rm -f $(BUILD_DIR)/.fuzz-syntax.log; \
	if [ -n "$$bad" ]; then \
		printf "\033[0;31m\n### Fuzz harnesses that no longer compile ###\033[0m\n" >&2; \
		printf "%s\n" "$$bad" >&2; \
		printf "\nNothing else in this Makefile builds tests/fuzz/, so this is the only\n" >&2; \
		printf "gate that would notice. Build one for real with: make fuzz-<target>\n" >&2; \
		exit 1; \
	fi; \
	printf "check-fuzz-harnesses: %s harnesses parse\n" "$$(ls tests/fuzz/*.cpp | wc -l)"

test: ## Make and run the Unit tests
test: $(APP_DIR)/$(TARGET) $(TEST_EXECUTABLES) $(TEST_GATES)
	@printf "\033[0;30;43m\n"
	@printf "############################\n"
	@printf "### Running Text tests   ###\n"
	@printf "############################\n"
	@printf "\033[0m\n\n"
	LD_LIBRARY_PATH="$(APP_DIR)" $(APP_DIR)/testText$(EXE_EXTENSION) --gtest_brief=1

	@printf "\033[0;30;43m\n"
	@printf "############################\n"
	@printf "### Running JSON tests   ###\n"
	@printf "############################\n"
	@printf "\033[0m\n\n"
	LD_LIBRARY_PATH="$(APP_DIR)" $(APP_DIR)/testJson$(EXE_EXTENSION) --gtest_brief=1

	@printf "\033[0;30;43m\n"
	@printf "############################\n"
	@printf "### Running CSV tests    ###\n"
	@printf "############################\n"
	@printf "\033[0m\n\n"
	LD_LIBRARY_PATH="$(APP_DIR)" $(APP_DIR)/testCsv$(EXE_EXTENSION) --gtest_brief=1

	@printf "\n############################\n"
	@printf "### Running All Tests    ###\n"
	@printf "############################\n\n"
# The `|| true` that used to end this line meant `make test` exited 0 with a
# failing suite.  Only the three named runs above could fail the build; the
# other sixty-four were decorative - their failures printed and were discarded.
# Every claim resting on "the suite is green" rested on this loop.
	@failed=""; \
	for test_exe in $(TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		printf "\n### Running $$test_name ###\n"; \
		if ! LD_LIBRARY_PATH="$(APP_DIR)" $$test_exe --gtest_brief=1; then \
			failed="$$failed $$test_name"; \
		fi; \
	done; \
	if [ -n "$$failed" ]; then \
		printf "\033[0;31m\n### Failing suites:%s ###\033[0m\n" "$$failed" >&2; \
		exit 1; \
	fi

# A suite that never started reports no tests at all - a missing shared
# library exits 127 before gtest prints a line. The row said FAIL, but the
# failure count came from the absent "[ FAILED ] n" line and so was zero, and
# a TOTAL of zero failures prints PASS. The run was green with a whole suite
# unexecuted. Anything that exited non-zero counts as at least one failure,
# and the passed tally never goes below zero when it does.
testHtmlSanitize: $(APP_DIR)/testHtmlSanitize$(EXE_EXTENSION) ## Run the focused HTML sanitizer tests
	LD_LIBRARY_PATH="$(APP_DIR)" $(APP_DIR)/testHtmlSanitize$(EXE_EXTENSION) --gtest_brief=1

test-quiet: ## Run tests with minimal output (one line per test suite)
test-quiet: $(APP_DIR)/$(TARGET) $(TEST_EXECUTABLES)
	@total_tests=0; total_passed=0; total_failed=0; total_time=0; failed_suites=""; \
	printf "\n\033[1;36m%-30s %8s %10s %s\033[0m\n" "Test Suite" "Tests" "Time" "Status"; \
	printf "\033[1;36m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	for test_exe in $(TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		output=$$(LD_LIBRARY_PATH="$(APP_DIR)" $$test_exe --gtest_brief=1 2>&1); \
		exit_code=$$?; \
		num_tests=$$(echo "$$output" | grep -oP '\[\s*=+\s*\]\s*\K\d+(?=\s+tests?)' | head -1); \
		time_ms=$$(echo "$$output" | grep -oP '\(\K\d+(?=\s*ms\s*total\))' | head -1); \
		[ -z "$$num_tests" ] && num_tests=0; \
		[ -z "$$time_ms" ] && time_ms=0; \
		total_tests=$$((total_tests + num_tests)); \
		total_time=$$((total_time + time_ms)); \
		if [ $$exit_code -eq 0 ]; then \
			total_passed=$$((total_passed + num_tests)); \
			printf "%-30s %8d %8dms \033[0;32mPASS\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
		else \
			failures=$$(echo "$$output" | grep -oP '\[\s*FAILED\s*\]\s*\K\d+' | head -1); \
			[ -z "$$failures" ] && failures=$$num_tests; \
			if [ $$failures -eq 0 ]; then failures=1; fi; \
			if [ $$failures -gt $$num_tests ]; then passed_here=0; \
			else passed_here=$$((num_tests - failures)); fi; \
			total_failed=$$((total_failed + failures)); \
			total_passed=$$((total_passed + passed_here)); \
			printf "%-30s %8d %8dms \033[0;31mFAIL\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
			failed_suites="$$failed_suites\n\033[0;31m=== $$test_name FAILURES ===\033[0m\n$$output\n"; \
		fi; \
	done; \
	printf "\033[1;36m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	if [ $$total_failed -eq 0 ]; then \
		printf "\033[0;32m%-30s %8d %6dms PASS\033[0m\n\n" "TOTAL" "$$total_tests" "$$total_time"; \
	else \
		printf "\033[0;31m%-30s %8d %6dms FAIL (%d failed)\033[0m\n" "TOTAL" "$$total_tests" "$$total_time" "$$total_failed"; \
		printf "$$failed_suites\n"; \
		exit 1; \
	fi

test-valgrind: ## Run all tests under valgrind (Linux only)
test-valgrind: $(APP_DIR)/$(TARGET) $(TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
# GTEXT_TEST_SLOWDOWN=20: the seed replays of the CSS fuzz harnesses bound their time (tests/css_test_support.h, slowdown()), and valgrind is about twenty
# times slower than a native run for a reason that is not the library; the bound is multiplied by it.
# VALGRIND_FLAGS carries --error-exitcode=1, so valgrind already reports a
# memory error as a non-zero status.  This loop simply did not look at it.
	@failed=""; \
	for test_exe in $(TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		printf "\033[0;30;43m\n"; \
		printf "############################\n"; \
		printf "### Running %s tests under Valgrind ###\n" "$$test_name"; \
		printf "############################"; \
		printf "\033[0m\n\n"; \
		if ! GTEXT_TEST_SLOWDOWN=20 LD_LIBRARY_PATH="$(APP_DIR)" valgrind $(VALGRIND_FLAGS) $$test_exe --gtest_brief=1; then \
			failed="$$failed $$test_name"; \
		fi; \
	done; \
	if [ -n "$$failed" ]; then \
		printf "\033[0;31m\n### Suites failing under valgrind:%s ###\033[0m\n" "$$failed" >&2; \
		exit 1; \
	fi
else
	@printf "\033[0;31m\n"
	@printf "Valgrind is only available on Linux\n"
	@printf "\033[0m\n"
	@exit 1
endif

test-valgrind-quiet: ## Run tests under valgrind with minimal output (Linux only)
test-valgrind-quiet: $(APP_DIR)/$(TARGET) $(TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
	@total_tests=0; total_passed=0; total_failed=0; total_time=0; failed_suites=""; \
	printf "\n\033[1;35m%-30s %8s %10s %s\033[0m\n" "Test Suite (Valgrind)" "Tests" "Time" "Status"; \
	printf "\033[1;35m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	for test_exe in $(TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		output=$$(GTEXT_TEST_SLOWDOWN=20 LD_LIBRARY_PATH="$(APP_DIR)" valgrind $(VALGRIND_FLAGS) $$test_exe --gtest_brief=1 2>&1); \
		exit_code=$$?; \
		num_tests=$$(echo "$$output" | grep -oP '\[\s*=+\s*\]\s*\K\d+(?=\s+tests?)' | head -1); \
		time_ms=$$(echo "$$output" | grep -oP '\(\K\d+(?=\s*ms\s*total\))' | head -1); \
		[ -z "$$num_tests" ] && num_tests=0; \
		[ -z "$$time_ms" ] && time_ms=0; \
		total_tests=$$((total_tests + num_tests)); \
		total_time=$$((total_time + time_ms)); \
		has_leak=$$(echo "$$output" | grep -c "are definitely lost\|are indirectly lost\|are possibly lost" || true); \
		if [ $$exit_code -eq 0 ] && [ $$has_leak -eq 0 ]; then \
			total_passed=$$((total_passed + num_tests)); \
			printf "%-30s %8d %8dms \033[0;32mPASS\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
		else \
			failures=$$(echo "$$output" | grep -oP '\[\s*FAILED\s*\]\s*\K\d+' | head -1); \
			[ -z "$$failures" ] && failures=0; \
			if [ $$exit_code -ne 0 ] && [ $$failures -eq 0 ]; then failures=1; fi; \
			if [ $$failures -gt $$num_tests ]; then passed_here=0; \
			else passed_here=$$((num_tests - failures)); fi; \
			if [ $$has_leak -gt 0 ]; then \
				total_failed=$$((total_failed + num_tests)); \
				printf "%-30s %8d %8dms \033[0;31mLEAK\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
			else \
				total_failed=$$((total_failed + failures)); \
				total_passed=$$((total_passed + passed_here)); \
				printf "%-30s %8d %8dms \033[0;31mFAIL\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
			fi; \
			failed_suites="$$failed_suites\n\033[0;31m=== $$test_name FAILURES/LEAKS ===\033[0m\n$$output\n"; \
		fi; \
	done; \
	printf "\033[1;35m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	if [ $$total_failed -eq 0 ]; then \
		printf "\033[0;32m%-30s %8d %6dms PASS\033[0m\n\n" "TOTAL" "$$total_tests" "$$total_time"; \
	else \
		printf "\033[0;31m%-30s %8d %6dms FAIL (%d failed)\033[0m\n" "TOTAL" "$$total_tests" "$$total_time" "$$total_failed"; \
		printf "$$failed_suites\n"; \
		exit 1; \
	fi
else
	@printf "\033[0;31m\n"
	@printf "Valgrind is only available on Linux\n"
	@printf "\033[0m\n"
	@exit 1
endif

# GTEXT_TEST_SLOWDOWN=8: the seed replays of the CSS fuzz harnesses bound their time (tests/css_test_support.h, slowdown()), and the sanitizers run them about seven times slower (the tree scope
# replay is 28 seconds native and 195 under them, against a bound of 60).
test-asan: ## Run all tests with AddressSanitizer + UndefinedBehaviorSanitizer (Linux only)
# LD_PRELOAD is cleared for each run: the ASan runtime has to be first in the
# initial library list, and a desktop-wide preload (Debian sets
# libgtk3-nocsd.so.0 in many sessions) gets ahead of it, at which point ASan
# aborts before the test starts.
test-asan: $(ASAN_APP_DIR)/$(ASAN_TARGET) $(ASAN_TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
	@printf "\033[0;36m\n"
	@printf "###########################################\n"
	@printf "### Running tests with ASan + UBSan    ###\n"
	@printf "###########################################\n"
	@printf "\033[0m\n"
# allocator_may_return_null=1 makes an oversized request return NULL instead of
# aborting the process.  Without it ASan treats "too big to allocate" as a fatal
# error, which makes every out-of-memory path in this library untestable under
# the sanitizer - the buffer growth tests ask for SIZE_MAX-sized capacities on
# purpose, to reach the overflow branches, and expect the documented
# GTEXT_*_E_OOM back.  Leak detection and every other check are unaffected.
	@for test_exe in $(ASAN_TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		printf "\033[0;30;43m\n"; \
		printf "############################\n"; \
		printf "### Running %s tests (ASan+UBSan) ###\n" "$$test_name"; \
		printf "############################"; \
		printf "\033[0m\n\n"; \
		GTEXT_TEST_SLOWDOWN=8 LD_PRELOAD= LD_LIBRARY_PATH="$(ASAN_APP_DIR)" ASAN_OPTIONS=detect_leaks=1:allocator_may_return_null=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 $$test_exe --gtest_brief=1 || exit 1; \
	done
	@printf "\033[0;32m\n"
	@printf "###########################################\n"
	@printf "### All tests passed with ASan + UBSan ###\n"
	@printf "###########################################\n"
	@printf "\033[0m\n"
else
	@printf "\033[0;31m\n"
	@printf "Sanitizer builds are currently only supported on Linux\n"
	@printf "\033[0m\n"
	@exit 1
endif

test-ubsan: ## Alias for test-asan (ASan+UBSan are run together)
test-ubsan: test-asan

# GTEXT_TEST_SLOWDOWN=30: the tree scope seed replay (tests/test-cssom-scope-fuzz-seeds.cpp) takes 28 seconds native and 761 under ThreadSanitizer, against a bound of 60 seconds times this factor.
test-tsan: ## Run all tests with ThreadSanitizer (Linux only)
# See the ThreadSanitizer block near ASAN_UBSAN_FLAGS for what this gate is
# for, why it builds every test rather than the three that run threads, and
# the two things not to copy here from the ASan target.
test-tsan: $(TSAN_APP_DIR)/$(TSAN_TARGET) $(TSAN_TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
	@sh tools/tsan/require-tsan-cutil.sh $(firstword $(TSAN_TEST_EXECUTABLES)) $(TSAN_APP_DIR)
	@printf "\033[0;36m\n"
	@printf "###########################################\n"
	@printf "### Running tests with ThreadSanitizer  ###\n"
	@printf "###########################################\n"
	@printf "\033[0m\n"
# halt_on_error=1 so that the first race fails the gate rather than being
# counted and passed over: TSan's default is to report and carry on, and a
# report with exit status 0 is a gate that cannot fail.
#
# second_deadlock_stack=1 costs some memory and makes a lock-order report name
# both sites, which is the difference between a report that can be acted on and
# one that says only that something is wrong.
#
# allocator_may_return_null=1 for the same reason the ASan target sets it, and
# found the same way: without it testJson dies in
# JsonBufferGrow.HybridSmallIncrementOverflowFallsBackToNeeded, which asks for
# a SIZE_MAX-sized capacity on purpose to reach the overflow branch and expects
# GTEXT_JSON_E_OOM back. TSan treats "too big to allocate" as fatal, so every
# out-of-memory path in this library is untestable under it otherwise. Race
# detection is unaffected; this option governs allocation-size errors only.
	@failed=""; \
	for test_exe in $(TSAN_TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		printf "\033[0;30;43m\n"; \
		printf "############################\n"; \
		printf "### Running %s tests (TSan) ###\n" "$$test_name"; \
		printf "############################"; \
		printf "\033[0m\n\n"; \
		LD_PRELOAD= LD_LIBRARY_PATH="$(TSAN_APP_DIR)" \
			GTEXT_TEST_SLOWDOWN=30 TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1:allocator_may_return_null=1 \
			$$test_exe --gtest_brief=1 || failed="$$failed $$test_name"; \
	done; \
	if [ -n "$$failed" ]; then \
		printf "\033[0;31m\nThreadSanitizer findings in:%s\033[0m\n" "$$failed" >&2; \
		exit 1; \
	fi
	@printf "\033[0;32m\n"
	@printf "###########################################\n"
	@printf "### All tests passed with TSan          ###\n"
	@printf "###########################################\n"
	@printf "\033[0m\n"
else
	@printf "\033[0;31m\n"
	@printf "Sanitizer builds are currently only supported on Linux\n"
	@printf "\033[0m\n"
	@exit 1
endif

test-tsan-quiet: ## Run TSan tests with minimal output (Linux only)
# **A test can fail under this gate without a race, and the first version of
# this recipe printed nothing when that happened.** It showed only the lines
# around `WARNING: ThreadSanitizer`, so a failure with no report - which is
# what a timing assertion or an exhausted resource looks like - left the
# operator with a test name, an exit status of 1, and no information at all.
# Seen once: testYamlParseScaling, whose DepthCostsLinearTime asserts a time
# ratio, failed in a full run with 0 reports and has not reproduced in 25
# subsequent runs idle, under eight spinning cores, and alongside a -j8
# rebuild. It peaks at 285 MB under TSan against 83 MB plain, which is the
# kind of thing that matters on a loaded box.
#
# So the no-report branch prints the test's own output instead. The cause of
# that one failure is still unknown, and the point of this note is that the
# next occurrence will say which half it was.
test-tsan-quiet: $(TSAN_APP_DIR)/$(TSAN_TARGET) $(TSAN_TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
	@sh tools/tsan/require-tsan-cutil.sh $(firstword $(TSAN_TEST_EXECUTABLES)) $(TSAN_APP_DIR)
	@races=0; failed=""; \
	printf "\n\033[1;33m%-34s %8s %s\033[0m\n" "Test Suite (TSan)" "Tests" "Status"; \
	for test_exe in $(TSAN_TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		output=$$(LD_PRELOAD= LD_LIBRARY_PATH="$(TSAN_APP_DIR)" \
			GTEXT_TEST_SLOWDOWN=30 TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1:allocator_may_return_null=1 \
			$$test_exe --gtest_brief=1 2>&1); \
		code=$$?; \
		num=$$(printf '%s' "$$output" | grep -oE '\[=+\] [0-9]+ tests? from' | grep -oE '[0-9]+' | head -1); \
		this=$$(printf '%s' "$$output" | grep -c 'WARNING: ThreadSanitizer'); \
		races=$$((races + this)); \
		if [ $$code -eq 0 ]; then \
			printf "%-34s %8s \033[0;32mok\033[0m\n" "$$test_name" "$${num:-?}"; \
		else \
			printf "%-34s %8s \033[0;31mFAILED rc=%s (%s race report(s))\033[0m\n" "$$test_name" "$${num:-?}" "$$code" "$$this"; \
			if [ "$$this" -gt 0 ]; then \
				printf '%s\n' "$$output" | grep -A 12 'WARNING: ThreadSanitizer' | head -40; \
			else \
				printf '%s\n' "$$output" | tail -40; \
			fi; \
			failed="$$failed $$test_name"; \
		fi; \
	done; \
	printf "\ntsan: %d ThreadSanitizer report(s)\n" "$$races"; \
	if [ -n "$$failed" ]; then \
		printf "\033[0;31mfailing:%s\033[0m\n" "$$failed" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mNo races reported.\033[0m\n"
else
	@printf "\033[0;31m\nSanitizer builds are currently only supported on Linux\n\033[0m\n"
	@exit 1
endif

check-tsan-plants: ## Plant a data race in the library and show that the ThreadSanitizer gate reports it (needs a cutil built with ThreadSanitizer in PREFIX)
# tools/tsan/check-tsan-plants.sh and tools/tsan/tsan-plants.txt: the unedited tree runs clean (the control), then each planted edit (a state published before what it
# publishes, an object freed by the first of its releases) is built and run alone and has to end with a ThreadSanitizer report. Not one of the gates of `make test`: it
# builds the library for ThreadSanitizer, needs the cutil of tools/tsan/require-tsan-cutil.sh, and takes minutes.
check-tsan-plants:
	@$(REQUIRE_PYTHON3); \
	sh tools/tsan/check-tsan-plants.sh "$(PREFIX)"

test-asan-quiet: ## Run ASan+UBSan tests with minimal output (Linux only)
test-asan-quiet: $(ASAN_APP_DIR)/$(ASAN_TARGET) $(ASAN_TEST_EXECUTABLES)
ifeq ($(OS_NAME), Linux)
	@total_tests=0; total_passed=0; total_failed=0; total_time=0; failed_suites=""; \
	printf "\n\033[1;33m%-30s %8s %10s %s\033[0m\n" "Test Suite (ASan+UBSan)" "Tests" "Time" "Status"; \
	printf "\033[1;33m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	for test_exe in $(ASAN_TEST_EXECUTABLES); do \
		test_name=$$(basename $$test_exe $(EXE_EXTENSION)); \
		output=$$(GTEXT_TEST_SLOWDOWN=8 LD_PRELOAD= LD_LIBRARY_PATH="$(ASAN_APP_DIR)" ASAN_OPTIONS=detect_leaks=1:allocator_may_return_null=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 $$test_exe --gtest_brief=1 2>&1); \
		exit_code=$$?; \
		num_tests=$$(echo "$$output" | grep -oP '\[\s*=+\s*\]\s*\K\d+(?=\s+tests?)' | head -1); \
		time_ms=$$(echo "$$output" | grep -oP '\(\K\d+(?=\s*ms\s*total\))' | head -1); \
		[ -z "$$num_tests" ] && num_tests=0; \
		[ -z "$$time_ms" ] && time_ms=0; \
		total_tests=$$((total_tests + num_tests)); \
		total_time=$$((total_time + time_ms)); \
		if [ $$exit_code -eq 0 ]; then \
			total_passed=$$((total_passed + num_tests)); \
			printf "%-30s %8d %8dms \033[0;32mPASS\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
		else \
			failures=$$(echo "$$output" | grep -oP '\[\s*FAILED\s*\]\s*\K\d+' | head -1); \
			[ -z "$$failures" ] && failures=$$num_tests; \
			if [ $$failures -eq 0 ]; then failures=1; fi; \
			if [ $$failures -gt $$num_tests ]; then passed_here=0; \
			else passed_here=$$((num_tests - failures)); fi; \
			total_failed=$$((total_failed + failures)); \
			total_passed=$$((total_passed + passed_here)); \
			printf "%-30s %8d %8dms \033[0;31mFAIL\033[0m\n" "$$test_name" "$$num_tests" "$$time_ms"; \
			failed_suites="$$failed_suites\n\033[0;31m=== $$test_name FAILURES ===\033[0m\n$$output\n"; \
		fi; \
	done; \
	printf "\033[1;33m%-30s %8s %10s %s\033[0m\n" "------------------------------" "--------" "----------" "------"; \
	if [ $$total_failed -eq 0 ]; then \
		printf "\033[0;32m%-30s %8d %6dms PASS\033[0m\n\n" "TOTAL" "$$total_tests" "$$total_time"; \
	else \
		printf "\033[0;31m%-30s %8d %6dms FAIL (%d failed)\033[0m\n" "TOTAL" "$$total_tests" "$$total_time" "$$total_failed"; \
		printf "$$failed_suites\n"; \
		exit 1; \
	fi
else
	@printf "\033[0;31m\n"
	@printf "Sanitizer builds are currently only supported on Linux\n"
	@printf "\033[0m\n"
	@exit 1
endif

sanitizer-help: ## Show help for sanitizer usage
	@printf "\033[1;36m\n"
	@printf "##############################################\n"
	@printf "### Sanitizer Testing (ASan + UBSan)      ###\n"
	@printf "##############################################\n"
	@printf "\033[0m\n"
	@printf "AddressSanitizer (ASan) detects:\n"
	@printf "  - Memory leaks\n"
	@printf "  - Use-after-free\n"
	@printf "  - Buffer overflows\n"
	@printf "  - Stack/heap corruption\n"
	@printf "\n"
	@printf "UndefinedBehaviorSanitizer (UBSan) detects:\n"
	@printf "  - Integer overflow/underflow\n"
	@printf "  - Null pointer dereference\n"
	@printf "  - Unaligned memory access\n"
	@printf "  - Division by zero\n"
	@printf "\n"
	@printf "ThreadSanitizer (TSan) detects, and the two above do not:\n"
	@printf "  - Data races\n"
	@printf "  - Lock-order inversions\n"
	@printf "\n"
	@printf "  It cannot be linked with ASan, so it has its own tree and target.\n"
	@printf "  This library keeps no mutable global state, so it is a standing\n"
	@printf "  guard on that rather than a hunt: see tests/test-concurrency.cpp\n"
	@printf "  and documentation/modules/Core.md section 7.\n"
	@printf "\n"
	@printf "Usage:\n"
	@printf "  make test-asan         - Run all tests with sanitizers (verbose)\n"
	@printf "  make test-asan-quiet   - Run all tests with sanitizers (summary)\n"
	@printf "  make test-ubsan        - Alias for test-asan\n"
	@printf "  make test-tsan         - Run all tests with ThreadSanitizer\n"
	@printf "  make test-tsan-quiet   - Run all tests with TSan (summary)\n"
	@printf "  make check-tsan-plants - Show the TSan gate reports a race planted in the library\n"
	@printf "  (test-tsan refuses a cutil that is not built with TSan: see the block above its flags)\n"
	@printf "\n"
	@printf "Sanitizers build separate instrumented libraries in:\n"
	@printf "  $(ASAN_APP_DIR)/\n"
	@printf "  $(TSAN_APP_DIR)/\n"
	@printf "\n"
	@printf "Note: Sanitizer builds are slower but catch more bugs.\n"
	@printf "      Use them before commits or releases.\n"
	@printf "\n"

# Removed duplicated run block and empty target stubs that previously caused
# "overriding recipe" warnings. The YAML test targets are defined above.

clean: ## Remove all contents of the build directories.
# Every tree, not just $(BUILD_DIR).  The sanitizer build is
# $(BUILD_DIR)-asan - a *sibling* of the ordinary one, not a child - so
# `rm -rf $(BUILD_DIR)` left it whole while this target's own help text
# says "directories", plural.  A workspace-wide clean left 55 object files
# here, and that is the stale-object trap with a clean's authority behind
# it: somebody who cleans to rule out a stale object has not ruled out the
# sanitizer one, and `make test-asan` relinks against whatever survived.
#
# The glob rather than a list, because the list is the thing that goes
# stale.  A library grows a tree - -asan here, -tsan and -fuzz elsewhere in
# the suite - and whoever adds it has no reason to think about a target
# five hundred lines away.  $(BUILD_DIR)-* covers every suffixed sibling
# there will ever be, and cannot match the cloned corpora, which are
# siblings of build/linux rather than of build/linux/release.
	-@rm -rvf $(BUILD_DIR) $(BUILD_DIR)-*

# Files will be as follows:
# /usr/local/lib/(SUITE)/
#   lib(SUITE)-(PROJECT)(BRANCH).so.(MAJOR).(MINOR)
#   lib(SUITE)-(PROJECT)(BRANCH).so.(MAJOR) link to previous
#   lib(SUITE)-(PROJECT)(BRANCH).so link to previous
# Where the dynamic loader configuration fragment goes. Overridable so a
# staged or user-prefix install has somewhere to write it; the default is the
# system location, which is what an ordinary `sudo make install` uses.
LDCONF_INSTALL_PATH ?= /etc/ld.so.conf.d

# Dependencies a consumer of this library needs on its own include path.
PC_REQUIRES := $(DEP_PCS)

# Where this project's own .pc file is installed. Defaults to the directory
# pkg-config is already being told to search, but separate from it so a
# staged install can write somewhere else without also redirecting lookups.
PKGCONFIG_INSTALL_PATH ?= $(PC_INSTALL_PATH)

# $(LDCONF_INSTALL_PATH)/(SUITE)-(PROJECT)(BRANCH).conf will point to $(LIB_INSTALL_PATH)/(SUITE)
# /usr/local/include/(SUITE)/(PROJECT)(BRANCH)
#   *.h copied from ./include/(PROJECT)
# /usr/local/share/pkgconfig
#   (SUITE)-(PROJECT)(BRANCH).pc created

install: ## Install the library globally, requires sudo
# Depends on all: install used to copy whatever happened to be in the build
# directory, so it could install a stale artifact or fail outright on a clean
# tree.
install: all
	# Installing the shared library.
	@mkdir -p $(LIB_INSTALL_PATH)/$(SUITE)
ifeq ($(OS_NAME), Linux)
# Install the .so file
	@cp $(APP_DIR)/$(TARGET) $(LIB_INSTALL_PATH)/$(SUITE)/
	@ln -f -s $(TARGET) $(LIB_INSTALL_PATH)/$(SUITE)/$(SO_NAME)
	@ln -f -s $(SO_NAME) $(LIB_INSTALL_PATH)/$(SUITE)/$(BASE_NAME)
	# Installing the ld configuration file.
	@if [ -n "$(LDCONF_INSTALL_PATH)" ]; then mkdir -p $(LDCONF_INSTALL_PATH); fi
	@if [ -n "$(LDCONF_INSTALL_PATH)" ]; then echo "$(LIB_INSTALL_PATH)/$(SUITE)" > $(LDCONF_INSTALL_PATH)/$(SUITE)-$(PROJECT)$(BRANCH).conf; fi
endif
ifeq ($(OS_NAME), Windows)
# The .dll goes in bin/, where the loader finds it once that directory is on
# PATH - Windows has no rpath. The import library goes where the .pc's -L
# points, lib/$(SUITE)/, as the .so does on Linux; in lib/ no -L named it.
	@mkdir -p $(BIN_INSTALL_PATH) $(LIB_INSTALL_PATH)/$(SUITE)
	@cp $(APP_DIR)/$(TARGET).a $(LIB_INSTALL_PATH)/$(SUITE)/
	@cp $(APP_DIR)/$(TARGET) $(BIN_INSTALL_PATH)/
endif
	# Installing the headers.
	# Removed first: this directory is owned entirely by this project and
	# branch, and copying over the top of it would leave headers behind that
	# have since been renamed or deleted.
	@rm -rf $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
	@mkdir -p $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
	@if [ -d include/ghoti.io ]; then \
		cp -r include/ghoti.io $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)/ ; \
	fi
	@if [ -n "$$(find $(GEN_DIR) -maxdepth 1 -name '*.h' 2>/dev/null)" ]; then \
		mkdir -p $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)/ghoti.io/$(PROJECT); \
		cp $(GEN_DIR)/*.h $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)/ghoti.io/$(PROJECT)/; \
	fi
	@if [ -d $(GEN_DIR)/ghoti.io ]; then \
		cp -r $(GEN_DIR)/ghoti.io $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)/ ; \
	fi
	# Installing the pkg-config files.
	@mkdir -p $(PKGCONFIG_INSTALL_PATH)
	@cat pkgconfig/$(SUITE)-$(PROJECT).pc | sed 's/(SUITE)/$(SUITE)/g; s/(PROJECT)/$(PROJECT)/g; s/(BRANCH)/$(BRANCH)/g; s/(VERSION)/$(VERSION)/g; s|(PC_LIB_DIR)|$(PC_LIB_DIR)|g; s|(PC_INCLUDE_DIR)|$(PC_INCLUDE_DIR)|g; s|(REQUIRES)|$(PC_REQUIRES)|g' > $(PKGCONFIG_INSTALL_PATH)/$(SUITE)-$(PROJECT)$(BRANCH).pc
ifeq ($(OS_NAME), Linux)
	# Running ldconfig.
	@if [ -n "$(LDCONF_INSTALL_PATH)" ]; then ldconfig >> /dev/null 2>&1; fi
endif
	@echo "Ghoti.io $(PROJECT)$(BRANCH) installed"

uninstall: ## Delete the globally-installed files.  Requires sudo.
	# Deleting the shared library.
ifeq ($(OS_NAME), Linux)
	@rm -f $(LIB_INSTALL_PATH)/$(SUITE)/$(BASE_NAME)*
	# Deleting the ld configuration file.
	@rm -f $(LDCONF_INSTALL_PATH)/$(SUITE)-$(PROJECT)$(BRANCH).conf
endif
ifeq ($(OS_NAME), Windows)
	@rm -f $(LIB_INSTALL_PATH)/$(SUITE)/$(TARGET).a
	@rm -f $(BIN_INSTALL_PATH)/$(TARGET)
endif
	# Deleting the headers.
	@rm -rf $(INCLUDE_INSTALL_PATH)/$(SUITE)/$(PROJECT)$(BRANCH)
	# Deleting the pkg-config files.
	@rm -f $(PKGCONFIG_INSTALL_PATH)/$(SUITE)-$(PROJECT)$(BRANCH).pc
	# Cleaning up (potentially) no longer needed directories.
	@rmdir --ignore-fail-on-non-empty $(INCLUDE_INSTALL_PATH)/$(SUITE)
	@rmdir --ignore-fail-on-non-empty $(LIB_INSTALL_PATH)/$(SUITE)
ifeq ($(OS_NAME), Linux)
	# Running ldconfig.
	@if [ -n "$(LDCONF_INSTALL_PATH)" ]; then ldconfig >> /dev/null 2>&1; fi
endif
	@echo "Ghoti.io $(PROJECT)$(BRANCH) has been uninstalled"

debug: ## Build the project in DEBUG mode
	make all BUILD=debug

install-debug: ## Install the DEBUG library globally, requires sudo
	make install BUILD=debug

uninstall-debug: ## Delete the DEBUG globally-installed files.  Requires sudo.
	make uninstall BUILD=debug

test-debug: ## Make and run the Unit tests in DEBUG mode
	make test BUILD=debug

watch-debug: ## Watch the file directory for changes and compile the target in DEBUG mode
	make watch BUILD=debug

test-watch-debug: ## Watch the file directory for changes and run the unit tests in DEBUG mode
	make test-watch BUILD=debug

docs: ## Generate the documentation in the ./docs subdirectory
	doxygen

docs-pdf: docs ## Generate the documentation as a pdf, at ./docs/(SUITE)-(PROJECT)(BRANCH).pdf
	cd ./docs/latex/ && make
	mv -f ./docs/latex/refman.pdf ./docs/$(SUITE)-$(PROJECT)$(BRANCH)-docs.pdf

cloc: ## Count the lines of code used in the project
	cloc src include tests Makefile

####################################################################
# Fuzzing (libFuzzer)
####################################################################
# The library sources are recompiled with clang's coverage instrumentation
# and linked into the harness, rather than the harness linking the ordinary
# shared library. That matters: libFuzzer steers its mutations by the
# coverage it observes, and against an uninstrumented library it sees only
# the harness file and degrades into random input generation.
#
# AddressSanitizer and UndefinedBehaviorSanitizer are on, since a parser
# reading one byte past a buffer is exactly the bug being looked for and it
# will not usually crash on its own.
FUZZ_CC ?= clang
FUZZ_CXX ?= clang++
FUZZ_CC_OK := $(shell which $(FUZZ_CC) 2>/dev/null)
# -fno-sanitize-recover=undefined for the same reason as ASAN_UBSAN_FLAGS: a
# fuzzer steers by crashes, and a UBSan finding that only prints is an input
# libFuzzer will never save as an artifact.
FUZZ_SAN := -fsanitize=address,$(UBSAN_CHECKS) \
            -fno-sanitize-recover=$(UBSAN_CHECKS) -fno-omit-frame-pointer -g -O1
FUZZ_LIB_FLAGS := $(FUZZ_SAN) -fsanitize=fuzzer-no-link
FUZZ_BIN_FLAGS := $(FUZZ_SAN) -fsanitize=fuzzer
# The fuzzers link cutil like everything else, so they need the same rpath the
# test binaries get from LDFLAGS; FUZZ_BIN_FLAGS does not include LDFLAGS.
ifdef PREFIX
FUZZ_RPATH := -Wl,-rpath,$(LIB_INSTALL_PATH)/$(SUITE)
endif
FUZZ_DIR := $(BUILD_DIR)/fuzz
FUZZ_OBJ_DIR := $(FUZZ_DIR)/objects
FUZZ_FLAGS_STAMP := $(FUZZ_OBJ_DIR)/.flags
FUZZ_APP_DIR := $(FUZZ_DIR)/apps
FUZZ_OBJECTS := $(patsubst src/%.c,$(FUZZ_OBJ_DIR)/%.o,$(SOURCES))
# Included here rather than added to DEPFILES, which is simply-expanded and
# defined long before FUZZ_OBJECTS exists.
-include $(FUZZ_OBJECTS:.o=.d)
FUZZ_CORPUS := tests/fuzz/corpus
# Long enough to be worth running, short enough for a coffee. Override for a
# real campaign: make fuzz FUZZ_TIME=3600
FUZZ_TIME ?= 60
# Extra libFuzzer arguments, e.g. FUZZ_ARGS=-seed=1 for a run that is the same every time.
FUZZ_ARGS ?=

# -MMD -MP -MF for the same reason as the release and ASan rules: without it a
# header change rebuilds nothing here, and the stale objects disagree with the
# fresh ones about struct layout.  That shows up as a fuzzer "finding" -
# a _Bool loaded as 255, a SEGV in free() - in code that is correct.
$(FUZZ_OBJ_DIR)/%.o: src/%.c $(FUZZ_FLAGS_STAMP) | $(LIBVER_GEN)
	@mkdir -p $(@D)
	@$(FUZZ_CC) $(FUZZ_LIB_FLAGS) -std=c17 -w $(INCLUDE) -c $< -MMD -MP -MF $(@:.o=.d) -o $@

# $1 = harness basename (fuzz_json), $2 = target suffix (json)
# The harnesses that share a test support header with the gtest programs link gtest too (its EXPECT_* are in the header).
FUZZ_EXTRA_LIBS_fuzz_css_container = `PKG_CONFIG_PATH=$(PKG_CONFIG_LOOKUP_PATH) pkg-config --libs gtest`

define fuzz-rule
fuzz-$2: ## Build the $2 fuzz harness (requires clang)
fuzz-$2: $$(FUZZ_APP_DIR)/$1

$$(FUZZ_APP_DIR)/$1: tests/fuzz/$1.cpp $$(FUZZ_OBJECTS)
	@if [ -z "$$(FUZZ_CC_OK)" ]; then \
		echo "fuzzing requires $$(FUZZ_CXX); install clang or set FUZZ_CC/FUZZ_CXX"; \
		exit 1; \
	fi
	@mkdir -p $$(@D) $$(FUZZ_CORPUS)
	@printf "\n### Building $1 ###\n"
	$$(FUZZ_CXX) $$(FUZZ_BIN_FLAGS) -std=c++20 -w $$(INCLUDE) \
		-o $$@ $$< $$(FUZZ_OBJECTS) $$(DEP_LIBS) $$(FUZZ_RPATH) $$(FUZZ_EXTRA_LIBS_$1)

fuzz-run-$2: ## Run the $2 fuzzer for $$(FUZZ_TIME) seconds
fuzz-run-$2: $$(FUZZ_APP_DIR)/$1
	@mkdir -p $$(FUZZ_CORPUS)/$2
	@printf "\n### Fuzzing $2 for $$(FUZZ_TIME)s ###\n"
	@$$(FUZZ_APP_DIR)/$1 $$(FUZZ_CORPUS)/$2 \
		-max_total_time=$$(FUZZ_TIME) -print_final_stats=1 $$(FUZZ_ARGS)
endef

$(eval $(call fuzz-rule,fuzz_json,json))
$(eval $(call fuzz-rule,fuzz_yaml,yaml))
$(eval $(call fuzz-rule,fuzz_yaml_writer,yaml-writer))
$(eval $(call fuzz-rule,fuzz_csv,csv))
$(eval $(call fuzz-rule,fuzz_toml,toml))
$(eval $(call fuzz-rule,fuzz_toml_writer,toml-writer))
$(eval $(call fuzz-rule,fuzz_ini,ini))
$(eval $(call fuzz-rule,fuzz_json_writer,json-writer))
$(eval $(call fuzz-rule,fuzz_csv_writer,csv-writer))
$(eval $(call fuzz-rule,fuzz_ini_writer,ini-writer))
$(eval $(call fuzz-rule,fuzz_json_records,json-records))
$(eval $(call fuzz-rule,fuzz_json_dupkeys,json-dupkeys))
$(eval $(call fuzz-rule,fuzz_markup_tree,markup-tree))
$(eval $(call fuzz-rule,fuzz_xml,xml))
$(eval $(call fuzz-rule,fuzz_xml_writer,xml-writer))
$(eval $(call fuzz-rule,fuzz_html_tokenizer,html-tokenizer))
$(eval $(call fuzz-rule,fuzz_html_tree,html-tree))
$(eval $(call fuzz-rule,fuzz_html,html))
$(eval $(call fuzz-rule,fuzz_html_serialize,html-serialize))
$(eval $(call fuzz-rule,fuzz_html_sanitize,html-sanitize))
$(eval $(call fuzz-rule,fuzz_encoding,encoding))
$(eval $(call fuzz-rule,fuzz_css_syntax,css-syntax))
$(eval $(call fuzz-rule,fuzz_css_bytes,css-bytes))
$(eval $(call fuzz-rule,fuzz_css_grammar,css-grammar))
$(eval $(call fuzz-rule,fuzz_css_values,css-values))
$(eval $(call fuzz-rule,fuzz_css_registry,css-registry))
$(eval $(call fuzz-rule,fuzz_css_compute,css-compute))
$(eval $(call fuzz-rule,fuzz_css_cascade,css-cascade))
$(eval $(call fuzz-rule,fuzz_css_custom,css-custom))
$(eval $(call fuzz-rule,fuzz_css_style,css-style))
$(eval $(call fuzz-rule,fuzz_css_transition,css-transition))
$(eval $(call fuzz-rule,fuzz_css_selector,css-selector))
$(eval $(call fuzz-rule,fuzz_css_match,css-match))
$(eval $(call fuzz-rule,fuzz_css_sheet,css-sheet))
$(eval $(call fuzz-rule,fuzz_cssom_decl,cssom-decl))
$(eval $(call fuzz-rule,fuzz_cssom_sheet,cssom-sheet))
$(eval $(call fuzz-rule,fuzz_cssom_document,cssom-document))
$(eval $(call fuzz-rule,fuzz_cssom_scope,cssom-scope))
$(eval $(call fuzz-rule,fuzz_css_condition,css-condition))
$(eval $(call fuzz-rule,fuzz_css_container,css-container))
$(eval $(call fuzz-rule,fuzz_css_atrule,css-atrule))

# Every format with a writer now has a harness for it. YAML and TOML had one
# and JSON, CSV and INI did not, which is the asymmetry that let an object of
# two or more members come out of gtext_json_writer_* as {"a":1,"b":,2} - not
# JSON, from calls that each returned OK - and let the CSV streaming writer
# ignore two options its table writer honours. A corpus of documents reaches a
# parse; it cannot reach a sequence of writer calls.
fuzz: ## Build and run every fuzzer for $(FUZZ_TIME) seconds each
fuzz: fuzz-run-json fuzz-run-yaml fuzz-run-yaml-writer fuzz-run-csv
fuzz: fuzz-run-toml fuzz-run-toml-writer fuzz-run-ini
fuzz: fuzz-run-json-writer fuzz-run-csv-writer fuzz-run-ini-writer
fuzz: fuzz-run-json-records fuzz-run-json-dupkeys fuzz-run-markup-tree
fuzz: fuzz-run-xml fuzz-run-xml-writer fuzz-run-html-tokenizer fuzz-run-html-tree fuzz-run-html fuzz-run-html-serialize
fuzz: fuzz-run-encoding fuzz-run-css-syntax fuzz-run-css-bytes fuzz-run-css-grammar fuzz-run-css-values fuzz-run-css-registry fuzz-run-css-compute fuzz-run-css-cascade fuzz-run-css-custom fuzz-run-css-style fuzz-run-css-transition fuzz-run-css-selector fuzz-run-css-match fuzz-run-css-sheet fuzz-run-cssom-decl fuzz-run-cssom-sheet fuzz-run-cssom-document fuzz-run-cssom-scope fuzz-run-css-condition fuzz-run-css-container fuzz-run-css-atrule

check-fuzz-plant-anchors: ## Fail if a planted edit of the XML, HTML, CSS or Encoding fuzz plants no longer applies to its source
# tools/check-fuzz-plant-anchors.py: each plant is a text that must occur exactly once in one source file, and a later commit
# that moves the text makes the plant fail to apply, which the gate that runs the fuzzer (check-*-fuzz-plants, a minute a plant
# and a fuzz build) reports only when someone runs it. This reads the sources and tables and nothing else, so it is in `make test`.
check-fuzz-plant-anchors:
	@$(REQUIRE_PYTHON3); \
	python3 tools/check-fuzz-plant-anchors.py

check-fuzz-seed-generators: ## Fail if the generated seeds of a CSS, XML, markup tree or Encoding fuzz corpus are not the bytes their generator writes, and show it
# tools/css/check-fuzz-seed-generators.py: each tools/css/make-fuzz-*-seeds.py and tools/xml/, tools/markup/ and tools/encoding/make-fuzz-seeds.py is run into an empty directory and compared with tests/fuzz/corpus (the same names and the same bytes;
# reproducers and the fuzzer's own finds are not seeds). A pin that moves a list a generator reads renumbers or renames seeds, and a corpus nobody wrote again stops being what the
# generator's comments say; --control makes the three ways it can differ (a byte, a name only in the corpus, a name only in the generator) and requires the report.
check-fuzz-seed-generators:
	@$(REQUIRE_PYTHON3); \
	python3 tools/css/check-fuzz-seed-generators.py && python3 tools/css/check-fuzz-seed-generators.py --control

check-plant-anchors: ## Fail if an edit of any plant list does not apply exactly once to its source, and show it
# tools/check-plant-anchors.py: every tab separated plant list of tools/conformance, tools/oracle and tools/encoding. A plant whose
# text matches nothing edits nothing, so the gate that is meant to fail on it passes; this reads the lists and sources only, and
# --controls makes each mistake in memory and requires the report.
check-plant-anchors:
	@$(REQUIRE_PYTHON3); \
	python3 tools/check-plant-anchors.py && python3 tools/check-plant-anchors.py --controls

check-xml-fuzz-plants: ## Plant a defect in a copy of the library and show each XML fuzzer finds it
# A fuzzer that has never failed has not been shown able to. tools/xml/plant-fuzz.py copies
# this tree to a scratch directory, edits one line of the library there, and runs the
# harness the edit is meant for for FUZZ_TIME seconds (ten plants, seven for the fuzzers and
# three for the differential, and two unedited controls); it must stop with a report, and an
# unedited copy must not. Needs clang, a minute a plant, the dependencies on PREFIX, and (for
# the three plants that run the differential) the container engine and the xml oracle image.
# Outside TEST_GATES: it builds and runs fuzzers.
check-xml-fuzz-plants:
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" python3 tools/xml/plant-fuzz.py --time $(FUZZ_TIME)

check-html-fuzz-plants: ## Plant a defect in a copy of the library and show the HTML tokenizer's, tree builder's, public API's and serializer's fuzzers find it
# The same check as check-xml-fuzz-plants, for tests/fuzz/fuzz_html_tokenizer.cpp,
# tests/fuzz/fuzz_html_tree.cpp, fuzz_html.cpp and fuzz_html_serialize.cpp:
# tools/html/plant-fuzz.py copies this tree to a scratch directory, edits one line of the
# tokenizer there, and runs the harness for FUZZ_TIME seconds (or replays a recorded
# reproducer); it must stop with a report, and an unedited copy must not. Needs clang,
# the dependencies on PREFIX, and about a minute a plant. Outside TEST_GATES: it builds and
# runs a fuzzer.
check-html-fuzz-plants:
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" python3 tools/html/plant-fuzz.py --time $(FUZZ_TIME)

# The CSS registry (src/css/tables/, generated from the pinned w3c/webref data by tools/css/gen-css-tables.py). Three gates, all in
# `make test`, none needing the network: the committed tables are what the generator writes from the pinned data (and the data is
# checked file by file against tools/css/WEBREF_SHA256); every grammar of the pin compiles and links against the generated resolver,
# or is listed with its reason in tools/css/UNRESOLVED_REFERENCES (stale and unlisted entries fail, and there is a floor); and the
# depth ledger tools/css/depth.tsv has no column that went from 1 to 0 and no property missing. The first needs the data
# (tools/css/fetch.sh) and python3; the others python3 and the built archive. check-css-registry-controls shows each gate fail.
check-css-tables: ## Fail if the committed CSS registry tables are not what the generator produces from the pinned webref data
check-css-tables:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	tools/css/run-registry-gates.sh tables

check-css-package: ## Fail if the tables and the @webref/css package disagree on a name or a syntax and the difference is not classified
check-css-package:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref-css/package,tools/css/fetch.sh); \
	tools/css/run-registry-gates.sh package

check-css-presentation: ## Fail if the table of presentation attributes is not what tools/css/svg_presentation.tsv says, does not agree with the properties that must be computable, or a sentence of SVG 2 or CSS Transforms 1 that the sources quote is not in the pinned page
check-css-presentation:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/svg2,tools/css/fetch.sh); \
	python3 tools/css/gen-presentation-table.py --check --controls && python3 tools/css/check-pinned-quotes.py && python3 tools/css/check-pinned-quotes.py --control

check-css-color: ## Fail if the color space tables are not what tools/css/color_spaces.tsv generates, or a space of Color 4 has no row, and show the gate refuse each
check-css-color:
	@$(REQUIRE_PYTHON3); \
	python3 tools/css/gen-color-tables.py --check && python3 tools/css/gen-color-tables.py --controls

check-css-color-cross: ## Compare the matrices, the Bradford adaptation and the transfer functions of the color computation with the color library's (skipped, and said so, where color is not installed)
# D1: text does not depend on color (the CSS spaces are not in it, and its math is the host's libm, which a stylesheet's meaning must not depend on), and this program,
# built only here, is the test that the two agree where they overlap. Where color is not installed the gate prints SKIPPED and exits 0, which is not a pass; GHOTI_ORACLE_REQUIRED=1
# or COLOR_CROSS_REQUIRED=1 (`make test COLOR_CROSS_REQUIRED=1`) makes an absent color a failure. The suite's install script builds color before text (color is text's optional
# dependency), so the gate runs there; a check of a build of text alone has to ask for the failure.
check-css-color-cross: $(APP_DIR)/$(STATIC_TARGET)
	@if ! PKG_CONFIG_PATH="$(PREFIX)/share/pkgconfig" pkg-config --exists ghoti.io-color-0 2>/dev/null; then \
		if [ -n "$$GHOTI_ORACLE_REQUIRED" ] || [ -n "$(COLOR_CROSS_REQUIRED)" ]; then echo "check-css-color-cross: the color library is not installed and the gate is required" >&2; exit 1; fi; \
		echo "check-css-color-cross: SKIPPED, the color library is not installed (this is not a pass)"; exit 0; \
	fi; \
	pc="$(DEP_PCS) ghoti.io-color-0"; \
	PKG_CONFIG_PATH="$(PREFIX)/share/pkgconfig" g++ -std=c++20 -O1 -I include/ -I $(GEN_DIR) $$(PKG_CONFIG_PATH="$(PREFIX)/share/pkgconfig" pkg-config --cflags $$pc) \
		tools/conformance/css_color_cross.cpp $(APP_DIR)/$(STATIC_TARGET) $$(PKG_CONFIG_PATH="$(PREFIX)/share/pkgconfig" pkg-config --libs $$pc) -lm \
		-Wl,-rpath,"$(PREFIX)/lib/ghoti.io" -o build/css-color-cross && build/css-color-cross

check-css-color-plants: ## Plant a defect in the color computation and show the tests that must see it fail
check-css-color-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-color.py

check-css-animation-plants: ## Plant a defect in the animation sampling and show the tests that must see it fail
check-css-animation-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-animation.py

check-css-transition-plants: ## Plant a defect in the transitions and show the tests that must see it fail
check-css-transition-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-transition.py

check-css-function-plants: ## Plant a defect in the evaluation of custom functions and show the tests that must see it fail
check-css-function-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-function.py

check-css-compute: ## Fail if a property of the pin is not classified for computed values, or the generated table or the ledger's computes column is stale
check-css-compute:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	tools/css/run-registry-gates.sh compute

check-css-typed: ## Fail if the table of Typed OM reification rules is not what the pinned draft makes, or the generator is not seen to fail
check-css-typed:
	@$(REQUIRE_PYTHON3); \
	test -f third_party/css/drafts/css-typed-om-1.bs || { echo "the pinned drafts are not in third_party/css/drafts. Fetch them:  tools/css/fetch.sh" >&2; exit 1; }; \
	python3 tools/css/gen-typed-reify.py --check && python3 tools/css/gen-typed-reify.py --controls

check-css-grammars: ## Fail if a grammar of the pinned data neither compiles nor is listed in tools/css/UNRESOLVED_REFERENCES
# (the archive is named in full: CONFORMANCE_LIB is defined further down, and a prerequisite list expands where it is read)
check-css-grammars: $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@$(REQUIRE_PYTHON3); \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh grammars

check-css-depth: ## Fail if a column of the depth ledger (tools/css/depth.tsv) went from 1 to 0, or a property is missing from it
check-css-depth: $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@$(REQUIRE_PYTHON3); \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh depth

check-css-table-objects: ## Fail if a generated CSS table would need a relocation or hold writable data, and show the gate refuses one that does
# The tables are const data with no pointer in them (css_tables.h), so the loader patches nothing for them; tools/css/check-table-relocations.sh
# reads the compiled objects, and is made to refuse an object compiled from a table of pointers and a writable one. It needs the library's objects.
check-css-table-objects: $(LIBOBJECTS)
	@tools/css/check-table-relocations.sh $(OBJ_DIR)/css/tables

check-css-registry-controls: ## Show the three CSS registry gates fail on a hand edit, a changed pin, a tampered list and planted library defects
check-css-registry-controls: $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref-css/package,tools/css/fetch.sh); \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh tables-controls && \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh grammars-controls && \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh depth-controls && \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh compute-controls && \
	$(CONFORMANCE_ENV) tools/css/run-registry-gates.sh package-controls

check-size-shifts: ## Fail if a source shifts an integer that may have 32 bits by 32 or more places (breaks the 32-bit build), and show the gate refuses each planted form
# `(size_t)1 << 40` is undefined where size_t has 32 bits and the 64-bit build accepts it, so only the i686 gate saw it. tools/check-size-shifts.py reads src,
# include and tests as tokens (comments and strings removed, a statement over lines, a count that is a #define, an enum or a const, a cast, a suffix, a hex
# literal, a variable's declared type) and refuses a constant shift of 32 or more of an operand that is narrow. Before it reads the tree it is made to refuse
# every form it once missed and to accept the fine ones (its own controls). In TEST_GATES: it needs only python3.
check-size-shifts:
	@$(REQUIRE_PYTHON3); \
	python3 -I tools/check-size-shifts.py

check-css-numbers: ## Fail if a CSS source reaches the host for a number again, and show the gate refuses a planted use
# CSS numbers are converted by the math library and written from its shortest digits, which read no locale, no rounding
# mode and no C library. tools/css/check-no-stand-in.sh reads src/css with comments removed and fails on any use of the
# conversion this library had before (gtext_number_*) or of strtod, printf and their kin; it then plants a use in a copy
# and requires the refusal, and plants one in a comment and requires none. In TEST_GATES: it needs only a C compiler.
check-css-numbers:
	@tools/css/check-no-stand-in.sh

check-css-libm: ## Fail if a CSS source or object refers to the C library's libm, and show the gate refuses a planted use
# Math, color and unit arithmetic is IEEE double through the math library only (gmath_sin, gmath_atan2 ...), so a result is the same on every
# host; tools/css/check-no-libm.sh reads src/css with comments removed and fails on an include of <math.h>, on any function or constant of it,
# and on the classification macros, and reads the undefined symbols of the compiled objects against the symbols libm exports (which sees a
# function whose address is taken and a name no list holds); it then shows both refuse a planted call, address, include and INFINITY and do
# not refuse a comment or arithmetic. It needs the library's objects, which `make test` has built; it is in TEST_GATES.
check-css-libm: $(LIBOBJECTS)
	@tools/css/check-no-libm.sh src/css $(OBJ_DIR)/css && tools/css/check-no-libm.sh src/animation $(OBJ_DIR)/animation

check-css-selectors: ## Fail if the selector tables are not what the generator writes from the pinned webref data and the supplement, or a row has no probe, and show it
# tools/css/gen-selector-tables.py: tools/css/selectors.tsv and src/css/css_selector_tables.h are generated from the `selectors` data of the pin (tools/css/WEBREF_COMMIT) and
# tools/css/selectors-supplement.tsv. A selector of the pin with no row, a stale row, a hand edit of either generated file and an implemented row that tests/css_selector_rows.h
# has no probe for each fail the gate, and --controls makes each mistake in a copy and requires the report.
check-css-selectors:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	python3 tools/css/gen-selector-tables.py --check && python3 tools/css/gen-selector-tables.py --controls

check-css-conditions: ## Fail if the media feature tables are not what the generator writes from the pinned webref data and the supplements, or a row has no probe, and show it
# tools/css/gen-condition-tables.py: tools/css/media-features.tsv and src/css/css_media_tables.h are generated from the `@media` descriptors of the pin (tools/css/WEBREF_COMMIT),
# tools/css/media-features-supplement.tsv and tools/css/atrules-supplement.tsv. A feature of the pin with no row, a stale row, a member the environment lacks, a hand edit of either
# generated file and an implemented row that tests/css_media_rows.h has no probe for each fail the gate, and --controls makes each mistake in a copy and requires the report.
check-css-conditions:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	python3 tools/css/gen-condition-tables.py --check && python3 tools/css/gen-condition-tables.py --controls

check-css-atrules: ## Fail if the at-rule tables and the scope ledger are not what the generator writes, or a ledger column regressed, and show it
# tools/css/gen-atrule-tables.py: src/css/css_atrule_tables.h and tools/css/atrule_depth.tsv are generated from the at-rules of the pin (tools/css/WEBREF_COMMIT), atrule_kinds.tsv, atrule_required.tsv,
# atrule_properties.tsv and counter_style_names.tsv. An at-rule of the pin with no row, a stale row, a kind or parent outside its closed set, a required descriptor the pin lacks, a hand edit of
# a generated file and a ledger column that went from 1 to 0 each fail the gate, and --controls makes each mistake in a copy and requires the report.
check-css-atrules:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	python3 tools/css/gen-atrule-tables.py --check && python3 tools/css/gen-atrule-tables.py --controls

check-cssom: ## Fail if the CSSOM tables (the IDL attribute names) are not what the generator writes from the pinned data and the algorithm, and show it refuse each mistake
# tools/css/gen-cssom-tables.py: tools/css/cssom_idl_names.tsv and src/css/cssom_tables.h are the "CSS property to IDL attribute" algorithm run over the properties of the pin. Every
# property has exactly one camel-cased attribute, no two properties share an attribute, the dashed attribute is the property's name, the names the pin lists for a property are
# exactly the derived ones, and a hand edit of a generated file each fail the gate, and --controls makes each mistake in a copy and requires the report. The second half is the interface
# ledger (tools/css/cssom_ledger.tsv, tools/css/check-cssom-ledger.py): every member of the CSSOM family of the pinned WebIDL has a row, an `implemented` row names functions of the installed
# headers and a test that calls the first, `binding` and `out` rows give their reason, and the browsers' record of which members they have (tools/oracle/css_cssom_idl_probe.json) covers the rows.
# The third is the cost ceiling: tools/conformance/CSS_CSSOM_KNOWN_COST against the instructions callgrind counted for each shape of tests/test-cssom-instructions.cpp at two sizes (the measurement is
# tools/conformance/css_cssom_cost_measured.json; tools/css/cssom-instructions.py measures again), with the controls that make it fail.
check-cssom:
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref/ed/css,tools/css/fetch.sh); \
	python3 tools/css/gen-cssom-tables.py --check && python3 tools/css/gen-cssom-tables.py --controls && \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/webref-idl/ed/idl,tools/css/fetch.sh) && \
	python3 tools/css/check-cssom-ledger.py --controls && python3 tools/oracle/css_cssom_idl_probe.py --check && \
	python3 tools/css/cssom-instructions.py --replay tools/conformance/css_cssom_cost_measured.json --controls

check-css-selector-plants: ## Plant a defect in the selector layer and show the tests that must see it fail
# tools/css/plant-selectors.py and tools/conformance/CSS_SELECTOR_PLANTS: each edit is compiled alone and linked ahead of the library into the test programs it names, which
# must fail; the unedited control must pass. No container engine is needed, so it is one of the gates of `make test`.
check-css-selector-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-selectors.py

check-css-atrule-plants: ## Plant a defect in the at-rule layer and show the tests that must see it fail
check-css-atrule-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-atrules.py

check-cssom-eval: ## Run the scoring interpreter's evaluator over its own corpus, and show the corpus fails on a planted defect in each part of it
# tools/css/check-cssom-eval.py: the pages of tools/css/eval-corpus/cases.txt (written for the evaluator, with hand-checked outcomes, and true in a JavaScript engine: `--node`), and with
# --controls a copy of the evaluator with one defect planted (a loop unrolled one short, assert_not_equals taken as equal, a closure over a loop variable sharing it, `+` of a number and a
# string, a function inlined with its caller's scope...) that the corpus has to fail. In TEST_GATES: it needs only python3.
check-cssom-eval:
	@$(REQUIRE_PYTHON3); \
	python3 -I tools/css/check-cssom-eval.py && python3 -I tools/css/check-cssom-eval.py --controls

check-css-script-plants: ## Plant a defect in the cascade, computed, inheritance and selector code and show that a test the scoring interpreter scores sees it
# tools/css/plant-script.py and tools/conformance/CSS_CSSOM_SCRIPT_PLANTS: each edit is compiled alone and linked ahead of the library's archive into the runner of the scoring interpreter, which runs
# the programs of the pinned pages; a test that passes without the edit has to fail with it (the plant that makes a layout-bound property look computed has to move a test out of UNSCORED_LAYOUT).
# Outside TEST_GATES: it needs the pinned web-platform-tests.
check-css-script-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/cssom,tools/css/fetch.sh)
	@$(REQUIRE_PYTHON3); \
	mkdir -p build/css-script-plants && python3 -I tools/css/extract-wpt-cssom.py "$(CSS_DATA_DIR)/wpt" build/css-script-plants >/dev/null && \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-script.py build/css-script-plants tools/conformance/css_cssom_script_suite.c

check-css-page-oracle: ## Ask Chromium and Firefox again what every page the scoring interpreter reads answers under its own testharness.js, and require the committed record
# tools/oracle/run-css-page-oracle.sh and tools/oracle/css_page_record.py: the record the CSSOM gate classifies failures from (tools/conformance/css_cssom_pagerecord.jsonl). The default gate reads it and
# refuses it when the pin, the harness, the driver or a page changed; this one asks the browsers (one pinned image, no network). Not one of the gates of `make test`: it needs a container engine.
check-css-page-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-page-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-page-oracle.sh --controls

check-cssom-plants: ## Plant a defect in the CSSOM layer and show the tests that must see it fail
# tools/css/plant-cssom.py and tools/conformance/CSS_CSSOM_PLANTS: each edit is compiled alone and linked ahead of the library's archive into the test programs it names, which must fail; the
# unedited control must pass. No container engine is needed.
check-cssom-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-cssom.py

check-css-condition-plants: ## Plant a defect in the media query layer and show the tests that must see it fail
# tools/css/plant-conditions.py and tools/conformance/CSS_CONDITIONS_PLANTS: each edit is compiled alone and linked ahead of the library's archive into the test programs it names, which
# must fail; the unedited control must pass. No container engine is needed, so it is one of the gates of `make test`.
check-css-condition-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-conditions.py

check-css-grammar-plants: ## Plant a defect in the Value Definition Syntax engine and show the grammar-corpus gate and the engine's tests fail
# tools/css/plant-grammar.py: each edit is compiled alone and linked ahead of the library into tests/test-css-grammar-corpus.cpp,
# test-css-grammar.cpp, test-css-values.cpp and test-css-grammar-edges.cpp, which must fail as the plant says; the unedited control must
# pass. The plants of the grammar and values fuzzers (tools/css/plant-fuzz.py) are run here too, as "fuzz-<name>", against the replay of
# those fuzzers' seed corpora, so the fuzzers' defect checks run without clang. No container engine is needed, so it is one of the gates of `make test`.
check-css-grammar-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/css/plant-grammar.py

check-css-fuzz-plants: ## Plant a defect in a copy of the library and show the CSS Syntax, CSS bytes, grammar and values fuzzers find it
# The same check as check-html-fuzz-plants, for tests/fuzz/fuzz_css_syntax.cpp, fuzz_css_bytes.cpp, fuzz_css_grammar.cpp and
# fuzz_css_values.cpp: tools/css/plant-fuzz.py copies this tree to a scratch directory, edits one line of src/css/ there, and runs the
# harness for FUZZ_TIME seconds (or replays the recorded seed that shows the defect, searching only if the seed has gone stale); it must
# stop with a report, and an unedited copy must not. Needs clang, the dependencies on PREFIX, and up to a minute a plant. Outside
# TEST_GATES: it builds and runs a fuzzer. The plants of the grammar and values fuzzers are also replayed through their seed tests
# (test-css-grammar-fuzz-seeds.cpp, test-css-values-fuzz-seeds.cpp), without clang, by check-css-grammar-plants, which is in TEST_GATES.
check-css-fuzz-plants:
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" python3 tools/css/plant-fuzz.py --time $(FUZZ_TIME)

# The quadratic-nesting suite (tests/test-quadratic.cpp, about two seconds): every shape of the spec's list (deep nesting up to and
# past the open-element limit, formatting mis-nesting, the adoption agency, reconstruction, implied ends, tables and templates,
# foster parenting, foreign content, fragments, attributes, runs of comments/NULs/references, every tokenizer state, the serializer,
# the decoders and encoders, the sniffer on 1 MiB of junk; and the XML parser's DTD: declarations of each kind, references to many
# entities and to one, entity expansion in content and attribute values, start tags against many attribute-list declarations) at
# n, 4n and 16n units, with the work counters (the tree builder's and the tokenizer's, the serializer's, the Encoding module's
# `steps`, the prescan's, the XML parser's `max_total_work` counter) held to a bound by ratio. No wall clock. The
# program is also one of the test programs `make test` runs; this is the named gate, and part of TEST_GATES.
check-html-quadratic: ## Hold the work counters of the quadratic-nesting shapes to a ratio bound at n, 4n and 16n
check-html-quadratic: $(APP_DIR)/$(TARGET) $(APP_DIR)/testQuadratic$(EXE_EXTENSION)
	@LD_LIBRARY_PATH="$(APP_DIR)" $(APP_DIR)/testQuadratic$(EXE_EXTENSION) --gtest_brief=1 --gtest_filter='Quadratic.EveryShape*:Quadratic.EveryGroup*:QuadraticControls.*' > $(APP_DIR)/quadratic.out 2>&1; \
	status=$$?; \
	grep -E '^[0-9]+ shapes, [0-9]+ failures$$|^group [a-z]' $(APP_DIR)/quadratic.out | tail -n 15; \
	if [ $$status -ne 0 ]; then cat $(APP_DIR)/quadratic.out >&2; printf "\033[0;31mcheck-html-quadratic: a shape grew faster than its bound\033[0m\n" >&2; exit 1; fi; \
	printf "\033[0;32mThe quadratic-nesting suite holds (%s).\033[0m\n" "$$(grep -E '^[0-9]+ shapes, [0-9]+ failures$$' $(APP_DIR)/quadratic.out)"

check-html-quadratic-plants: ## Plant a quadratic in each layer and show the quadratic-nesting suite fails on the shapes it should
# tools/html/plant-quadratic.py: many edits (four of them the computed-value layer, each a real change to the code: a custom-property table rebuilt name by name at every level, a set that reads every name of the map, a calculation's walk that reads the results below it for every node, a layer list read again for each layer; the reset of the insertion mode walks the stack, a scope check walks it, a stack removal
# re-derives it all, the attribute table has one bucket, the serializer finds its ancestors by walking them, the decoder looks back
# over the stream, the sniffer reads past its window; the XML parser's declaration walks the earlier bindings, its start tag walks
# every declaration, its reference walks every entity), each compiled alone and linked ahead of the library into tests/test-quadratic.cpp,
# which must fail naming a shape the plant is meant to slow; and the unedited control, which must pass. About a minute. Outside TEST_GATES.
check-html-quadratic-plants: $(APP_DIR)/$(STATIC_TARGET)
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" python3 tools/html/plant-quadratic.py

check-html-quadratic-instructions: ## Record the instructions callgrind counts for the quadratic-nesting shapes (not a gate): the counters' cross-check
# tools/html/quadratic-instructions.py runs each shape at n, 4n and 16n under valgrind --tool=callgrind and prints the growth of the
# instructions beside the growth of the counter, flagging a shape where the machine's work grows faster than the counted work (the
# counters see only what their author put them beside). About five minutes with three jobs. Exit status 0 whatever is flagged.
check-html-quadratic-instructions: $(APP_DIR)/testQuadratic$(EXE_EXTENSION)
	@$(REQUIRE_PYTHON3); \
	python3 tools/html/quadratic-instructions.py --binary $(APP_DIR)/testQuadratic$(EXE_EXTENSION) --jobs 3

fuzz-clean: ## Remove the fuzz build (keeps the corpus)
fuzz-clean:
	-@rm -rf $(FUZZ_DIR)

# Every conformance target links the library the build just made, so every one
# of them names it as a prerequisite and tells the script where it is.
#
# Neither used to be true. The nine targets below had no prerequisites at all
# and each script globbed `build/*/release/apps/*.a`, taking whatever was there:
# the absent case was handled and the *stale* case was not, so a score could
# describe code that had already been edited away. It did, twice, on
# 2026-09-28 - a planted defect looked undetectable until the archive was
# rebuilt by hand. The glob also hardcoded `release`, so `BUILD=debug` scored
# the release archive or nothing.
#
# The archive is a normal prerequisite and the shared library an order-only one,
# which is the same shape the example rules use and for the same reason: each
# runner links $(STATIC_TARGET), so a change to the library has to relink it,
# while $(TARGET) is named only so that a conformance target on a clean tree
# leaves the tree in the state `all` would. The runner's own rpath points at
# $(PREFIX) for cutil and chron and does not want this library shared.
CONFORMANCE_LIB := $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
CONFORMANCE_ENV := PREFIX="$(PREFIX)" DEP_PCS="$(DEP_PCS)" \
	ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)"

conformance: ## Score the YAML parser against yaml-test-suite (clones it on first use)
conformance: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run.sh

conformance-roundtrip: ## Round-trip yaml-test-suite through all three YAML writers
conformance-roundtrip: $(CONFORMANCE_LIB)
	@echo "--- the DOM writer, flow style ---"
	@$(CONFORMANCE_ENV) YTS_RT_MIN=100 tools/conformance/run.sh roundtrip
	@echo "--- the DOM writer, block style ---"
	@$(CONFORMANCE_ENV) YTS_RT_BLOCK=1 YTS_RT_MIN=100 tools/conformance/run.sh roundtrip
	@echo "--- the streaming writer ---"
	@$(CONFORMANCE_ENV) YTS_RT_STREAM=1 YTS_RT_MIN=100 tools/conformance/run.sh roundtrip

conformance-fastpath: ## Check the YAML JSON fast path against the general parser
conformance-fastpath: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) YTS_FP_MIN=100 tools/conformance/run.sh fastpath

conformance-json: ## Score the JSON parser against JSONTestSuite (clones it on first use)
conformance-json: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-json.sh

conformance-csv: ## Score the CSV parser against csv-spectrum (clones it on first use)
conformance-csv: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-csv.sh

# The target itself is outside TEST_GATES (its scoring half runs in check-conformance-vectors, below): it wants the pinned suite,
# which a fresh clone does not have until tools/xml/fetch.sh has run. With the
# data absent it fails and says so; it does not skip. The data directory is
# named here, and not only in the script, so that this target and
# `make conformance-all` fail the same way.
XML_DATA_DIR := third_party/xml

# Measured against the pinned xmlconf corpus: 875 XML 1.0 (872 before the Shift_JIS, EUC-JP and ISO-2022-JP documents were read) and 64 XML 1.1
# documents complete the round trip. The prior pooled floor of 1,222 exceeds
# the current total of 936; these per-version floors retain the XML 1.0 baseline
# and cannot be satisfied by XML 1.1 cases.
XML_ROUNDTRIP_FLOORS := XMLCONF_MIN_ROUNDTRIP_10=875 XMLCONF_MIN_ROUNDTRIP_11=64

conformance-xml: ## Score the XML parser against the pinned W3C XML Conformance Test Suite
conformance-xml: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(XML_DATA_DIR)/xmlconf,tools/xml/fetch.sh)
	@$(CONFORMANCE_ENV) XMLCONF_MIN_SCORED_10=1400 XMLCONF_MIN_SCORED_11=220 $(XML_ROUNDTRIP_FLOORS) XMLCONF_MAX_ROUNDTRIP_REFUSED=22 XMLCONF_MAX_ENTITY=103 XMLCONF_MAX_DECLINED=0 tools/conformance/run-xml.sh

# The target itself is outside TEST_GATES (its scoring half runs in check-conformance-vectors, below): it wants the pinned vectors,
# which a fresh clone does not have until tools/html/fetch.sh has run. With the
# data absent it fails and says so; it does not skip.
conformance-html-tokenizer: ## Score the HTML tokenizer against the pinned html5lib-tests tokenizer vectors
conformance-html-tokenizer: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/tokenizer,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) HTML_TOKENIZER_MIN_SCORED=7000 tools/conformance/run-html-tokenizer.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-html-tokenizer.sh --controls

conformance-html-tree: ## Score the HTML tree builder against the pinned web-platform-tests tree-construction vectors
conformance-html-tree: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-html-tree.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-html-tree.sh --controls

# The encoding vectors of html5lib-tests (82 of them): which encoding the parser decides on, held to the prescan alone and to the whole parser, and
# to the incremental parser cut every way. The scoring half is in check-conformance-vectors; this adds the controls (about fifteen seconds).
conformance-html-encoding: ## Score the HTML parser's choice of encoding against html5lib-tests' encoding vectors
conformance-html-encoding: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/encoding,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-html-encoding.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-html-encoding.sh --controls

conformance-html-tree-asan: ## The HTML tree builder's vector gate with the library and the runner under ASan + UBSan
conformance-html-tree-asan: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-html-tree.sh --sanitize

# The serializer's vector gate: html5lib-tests' serializer vectors (230, and the 18 that have an XHTML variant) and the
# round trip of the tree-construction vectors' trees, each stable or explained by a case the standard names. The
# first half of check-conformance-vectors scores them; this target adds the controls (about a minute: it builds and
# runs the planted defects of tools/conformance/HTML_SERIALIZER_PLANTS). The vectors are not tracked: with them
# absent REQUIRE_DATA fails the gate and names tools/html/fetch.sh.
conformance-html-serializer: ## Score the HTML serializer against html5lib-tests' serializer vectors and round-trip the tree vectors
conformance-html-serializer: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/serializer,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-html-serializer.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-html-serializer.sh --controls

conformance-html-serializer-asan: ## The HTML serializer's vector gate with the library and the runner under ASan + UBSan
conformance-html-serializer-asan: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/serializer,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-html-serializer.sh --sanitize

# The CSS Syntax vector gate: css-parsing-tests (pinned by commit, tools/css/CSS_PARSING_TESTS_COMMIT) and the tables of
# web-platform-tests' css/css-syntax (tools/css/WPT_COMMIT), turned into vectors by tools/css/extract-wpt.py; every case
# passes or is listed in tools/conformance/CSS_SYNTAX_EXCEPTIONS with the draft's answer and its sentence, every case
# round-trips, and there is a floor. The scoring half is in check-conformance-vectors; this target adds the controls
# (the gate made to fail on purpose, and fifteen rules of the standard undone in a copy of the library, about twenty
# seconds). The data is not tracked: with it absent REQUIRE_DATA fails the gate and names tools/css/fetch.sh.
CSS_DATA_DIR := third_party/css
CSS_SYNTAX_FLOOR := CSS_SYNTAX_MIN_SCORED=480

conformance-css-values: ## Score the CSS value layer (math, colors, functions) against the pinned WPT css-values and css-color tests, and show the gate fails
# tools/conformance/run-css-values.sh: the value tests of web-platform-tests' css/css-values and css/css-color/parsing, read by
# tools/css/extract-wpt-values.py (needs python3) from the checkout pinned in tools/css/WPT_COMMIT; every failure is listed in
# tools/conformance/CSS_VALUES_EXCEPTIONS with the sentence of the served draft that decides it, stale entries fail, and the
# controls plant defects in a copy of the library.
conformance-css-values: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-values,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-color/parsing,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-css-values.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-css-values.sh --controls

# The property vector gate: the calls of web-platform-tests' css/ property parsing tests (test_valid_value, test_invalid_value,
# test_shorthand_value ...) read as data by tools/css/extract-wpt-props.py from the checkout pinned in tools/css/WPT_COMMIT, scored by
# tools/conformance/css_property_suite.py against the generated registry. Every failure is listed, one line a case: in
# CSS_PROPERTY_EXCEPTIONS when the page's expectation does not bind (a class and the sentence of the served draft), in
# CSS_PROPERTY_DEFECTS when the library is wrong (an owner, and a ceiling that only goes down); the calls the extractor cannot read are
# tools/css/UNEXTRACTED, the properties the pin does not have are CSS_PROPERTY_ABSENT, and the depth ledger's wpt column is regenerated
# from the scored set. The scoring half is in check-conformance-vectors; this target adds the controls (the gate made to fail on
# purpose, and the library built with a rule undone: tools/conformance/CSS_PROPERTY_PLANTS).
CSS_PROPERTY_FLOOR := CSS_PROPERTY_MIN_SCORED=9301 CSS_PROPERTY_MAX_DEFECTS=0

# The computed-value gate: the `test_computed_value` calls of the pinned web-platform-tests pages, asked of this library in the document each page builds (tools/css/extract-wpt-
# computed-pages.py) with the page's rules that need no selector matching, as the browsers resolve a computed value (tools/oracle/css_resolved.h). Every scored case passes or is
# listed (tools/conformance/CSS_COMPUTED_EXCEPTIONS with a sentence of the served text, CSS_COMPUTED_DEFECTS with an owner under a ceiling that only goes down), every page that is not
# scored is listed (UNSCORED_COMPUTED), and the gate is made to fail (--controls). tools/conformance/run-css-computed.sh --regenerate writes the lists.
CSS_COMPUTED_FLOOR := CSS_COMPUTED_MIN_SCORED=4532 CSS_COMPUTED_MAX_DEFECTS=0
CSS_CONDITIONS_FLOOR := CSS_CONDITIONS_MIN_SCORED=240
CSS_CSSOM_FLOOR := CSS_CSSOM_MIN_SCORED=417 CSS_CSSOM_MIN_PAGES=97 CSS_CSSOM_MAX_DEFECTS=0 CSS_CSSOM_MIN_FRACTION=5447 \
	CSS_CSSOM_SCRIPT_MIN_SCORED=21822 CSS_CSSOM_SCRIPT_MIN_PAGES=1194 CSS_CSSOM_SCRIPT_MAX_DEFECTS=0 CSS_CSSOM_SCRIPT_MAX_LAYOUT=891 CSS_CSSOM_SCRIPT_MAX_TIMELINE=0 CSS_CSSOM_SCRIPT_MAX_UA=3
# What moved with the values a page's control flow depends on (tools/conformance/CSS_CSSOM_SCRIPT_REVEALS), the feature value maps and `constructor.name`: the floors of scored tests and pages go UP, from
# 21,751 tests of 1,180 pages to 21,822 of 1,194, and the scored fraction from 5,429 to 5,447 in ten thousand. The layout ceiling goes up by 12, from 879 to 891: every one of the twelve is a test that was not read before and reads a value that needs a layout
# (`width` five times in scroll-marker-group-003.html, `transform` five times in transform-2d-getComputedStyle-001.html and once in trig-functions-with-runtime-angle-arguments.html, `margin-left`
# once in css-style-declaration-modifications.html; UNSCORED_LAYOUT names them).
# What moved with the strings the page cuts, searches and parses (`substr`, `substring`, a literal pattern, `parseInt`, text written back): the floor of scored tests goes UP from 21,506 to 21,751 and the
# fraction from 5,369 to 5,429 in ten thousand. The layout ceiling goes up by 20, from 859 to 879: every one of the twenty is a test that was not read before and reads a used size (`width`, `height`,
# `block-size`: UNSCORED_LAYOUT names it).
# What moved with the Typed OM property battery (the testsuite.js pages) and the interpreter's choices on values only the library has: the floors of scored tests and pages go UP, from 9,149 tests of
# 825 pages to 21,506 of 1,180, and the scored fraction from 2,428 to 5,369 in ten thousand (the CSSOM touch pattern now takes the Typed OM pages). The layout ceiling goes up by 13, from 846 to
# 859: every one of the thirteen is a test of a page that was not read before (UNSCORED_LAYOUT names its property), among them the three of anchor-typed-om.html and position-try-typed-om.html,
# whose computed values hold anchor() or a position-try fallback and so need an anchor box. The user-agent-sheet ceiling goes down from 4 to 3; the defect ceiling stays 0.
# What moved with the lists of the page's own elements (`document.querySelectorAll('div[data-name]')` is read from the markup while nothing has changed the tree, so a loop over it makes its tests when the
# page is read) and the tree-scoped names of the other at-rules: the floors of scored tests and pages go UP, from 8,807 tests of 792 pages to 8,831 of 800 (css-mixins' function-shadow.html, -container.html
# and function-definition-scope.html are read, and seven pages that loop over a list of elements, such as css-transitions' transition-base-response-003.html); the layout ceiling goes up by five, 840 to
# 845 (two container-size tests of function-shadow-container.html and the `width` and `min-width` reads of pages that were unread); the defect ceiling stays 0: two library defects the new pages found are fixed
# (a transition's value at its start time, `*::part()` of the host's own tree), and the exceptions of the old reading are gone (attr-security-transition-interpolated #0 and #2, multiple-scopes #8).
# What moved with the tree-scoped names (shadow trees: `@function`, `@mixin`, `@keyframes`, `@scope (:host)`, the tree-counting functions): the ceiling of defects goes DOWN from 8 to 0 (scope-shadow #0..#5,
# keyframes-006 #0 and tree-scoped-sibling-function #0 pass), and the floors go UP from 8,805 tests of 791 pages to 8,807 of 792: css-mixins/functions/function-shadow-animations.html (Chromium passes all three,
# Firefox has no `@function`) and function-shadow-cache.html are read now that css-mixins' utils.js is a modeled helper; the layout ceiling goes up by their two `width` tests (838 to 840).
# What moved with the pages that wait for more than one thing (a wait_for() called now and awaited later), the interpolation harness's own pages, and the listeners that count or collect: the floors of scored
# tests and pages go UP, from 5,863 of 731 pages to 5,967 of 746; no ceiling moves (defects 8,
# layout 773: the grid pages of the harness read a track list that needs a layout and are not read, the pages the runner would take a quarter of an hour for are not read, see the evaluator).
# What moved with the before-change style of a transition whose effect script replaced: the ceiling of defects goes DOWN from 11 to 8. KeyframeEffect-setKeyframes #3, #6 and #7 of css-transitions pass:
# the reversal starts from the value the effects have at the time of the style change event, composited over the previous event's value without its animations, and the runner no longer brings the
# style up to date before a seek (a change of the style and two seeks are one style change event). The eight that stay are the shadow-tree ones of before.
# What moved with the transform lists, the replacement of effects and the whole-document update (CSS-PLAN.md C5e32): the ceiling of defects goes DOWN from 42 to 11. Twenty transform tests
# (CSS Transforms 1 and 2 interpolate functions of one primitive and the rest through matrices), two of Document.getAnimations() (the runner did not update the style of the whole document at a read of a
# page that animates, from its first test on; they were never ::marker defects), two of getKeyframes() of a CSS animation, and seven of setKeyframes() and effect = ... on the effect of a CSS transition
# pass. Three stay defects (KeyframeEffect-setKeyframes #3, #6, #7 of css-transitions: the tracker's before-change value of a reversed transition whose effect script replaced), and eight are the shadow-tree
# ones of before.
# What moved with animate() and the effects of Animations (CSS-PLAN.md C5e31): 103 more tests of 14 more pages are scored (5,863 of 731), 24 more tests need a layout (749 to 773: a reflow of the
# page the script reads), and THIRTY-FOUR more tests are defects (the ceiling goes UP from 8 to 42, because pages that the interpreter could not read before are read now and answer where the library
# is short: twenty of css-transforms/animation/transform-interpolation-inline-value.html, where two transform lists whose functions differ in name but share a family are interpolated as a discrete
# pair; ten of the keyframes and the effect of a CSS animation or transition, which are read-only objects here; two of ::marker transitions at a document style update; two of getKeyframes() of a CSS
# animation; each is a line of CSS_CSSOM_SCRIPT_EXCEPTIONS with its owner).
# What moved with the pin of web-platform-tests of 2026-11-10 (CSS-PLAN.md C5e21): the scored counts and pages go up with the new pages that are read (a floor that goes up); the share of the touched
# tests that is scored goes from 2196 to 2190 in ten thousand because 1,300 of the 1,500 added tests are reftests and layout tests, which no gate here scores (a floor that goes down, with its
# reason); 27 pages need a layout that did not (the ceiling of layout tests goes from 631 to 658); and ONE defect is above the old ceiling of 0 (highlight-cascade-currentcolor-color-mix.html#0:
# a color-mix() with currentcolor in a highlight's color is inherited unresolved; written as a spec in the plan, not built).
# What moved with the reading of shadow trees and matchMedia pages: 525 more tests of 63 more pages are scored (5,611 of 670), the scored share goes from 2190 to 2395 in ten thousand, ten more
# tests need a layout (658 to 668), one more is a user-agent default (3 to 4), and EIGHT tests are defects (the ceiling goes from 0 to 8: six of @scope with :host in a shadow tree's sheet, the
# @keyframes of a shadow tree's sheet, and sibling-index() through ::part; each is a line of CSS_CSSOM_SCRIPT_EXCEPTIONS with its owner).
# What moved with the scoring interpreter's event loop (the transition pages that wait: promise_test, frames, timers, EventWatcher): 65 more tests of 12 more pages are
# scored (5,676 of 682), the scored share goes from 2395 to 2418 in ten thousand, ten more tests need a layout (668 to 678: a read of `width` after a transition), and TEN more tests are defects (the
# ceiling goes from 8 to 18: an interpolated background-position-x/y that keeps its origin keyword, an interpolated sRGB color that is not rounded, the integer of counter-increment interpolated where the
# browsers are discrete, and `@starting-style` not applied to the first style of an element; each is a line of CSS_CSSOM_SCRIPT_EXCEPTIONS with its owner).
# What moved with the fixes of the recorded defects: the ceiling of defects goes DOWN from 18 to 11. `@starting-style` for the first style (six tests) and the rounding of an interpolated
# sRGB color (one) are fixed; the integer of counter-increment (one) is `served-text` (Web Animations 1: the components of a computed value type are combined, and the identifiers are equal); the two
# background-position tests stay defects, with a reason that says why (the text keeps the origin keyword, as every static read of the library does, and css-backgrounds-4 is not pinned among the drafts); and
# TWO tests of css-values/attr-security-transition-interpolated.html are `served-text` (a transition is at its start time at the first style update: Transitions 1, "at or before the start time") and ONE
# test of attr-security-transition.html is a new defect (the attr() taint of a custom property value does not survive a transition: not built), found because `@starting-style` now starts the transition.
# What moved with `getAnimations()` and the timing of an effect (the Web Animations model's first stage): the pages of css-animations and css-transitions that read `getAnimations()` and the members of what it
# returns are read when they load the helper of the animation pages (css/css-animations/support/testcommon.js, modeled like the transition pages' helper) and have a test to score. 12 more pages are scored
# (694), 24 more tests (5,700; all pass), seven more need a layout (678 to 685: tests of the new pages that read a used `width`), and the share of the touched tests that is scored goes from 2418 to
# 2405 in ten thousand (a floor that goes down: 240 tests of the pages that are read now were counted as one test each while their helper was not modeled, and the 24 scored are not as many as the 240).
# What moved with the pin of the drafts of 2026-11-18: css-backgrounds-4 is pinned, so the two interpolated background-position tests are `served-text` (Backgrounds 4: the computed value keeps an origin keyword) and the ceiling of defects goes DOWN from 11 to 9. The attr() taint of a transitioned custom property is built (css-values/attr-security-transition.html#0 passes), so the ceiling goes DOWN again, 9 to 8.
# What moved with the Animation state machine's scoring (an `Animation` object that script calls methods on, and promises the runner awaits): 60 more tests of 23 more pages are scored (5,760 tests of 717 pages;
# all pass), the scored share goes from 2405 to 2428 in ten thousand (a floor that goes up), and 64 more tests need a layout (685 to 749: the ceiling of layout tests goes UP, because the pages of the
# CSSAnimation and CSSTransition methods read `margin-left` and `transform` after they act on an animation, whose used values need a layout, and those tests are now read; each is a line of UNSCORED_LAYOUT).
# The ceiling of defects stays 8: four defects the new pages found (the addition and the padding of filter lists, a `::before`, `::after` or `::marker` that is no longer generated keeping its transitions, `lh` in
# `font-size`) were library defects and are fixed.

conformance-css-computed: ## Score the computed values against the pinned WPT computed-value tests, and show the gate fails
conformance-css-computed: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-grid/parsing,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_COMPUTED_FLOOR) tools/conformance/run-css-computed.sh && \
	$(CONFORMANCE_ENV) $(CSS_COMPUTED_FLOOR) tools/conformance/run-css-computed.sh --controls

conformance-css-selectors: ## Score selector parsing and serialization against the pinned WPT selector tests, and show the gate fails
# tools/conformance/run-css-selectors.sh: the `test_valid_selector`, `test_valid_forgiving_selector` and `test_invalid_selector` calls of web-platform-tests' css/ pages
# (read as data by tools/css/extract-wpt-props.py from the checkout pinned in tools/css/WPT_COMMIT), each selector read as `insertRule(selector + "{}")` reads it, scored by
# tools/conformance/css_selector_suite.py. Every failure is a line of CSS_SELECTOR_EXCEPTIONS with a class and a reason, the rule vectors that are not scored are in
# UNSCORED_SELECTORS, and --controls makes the gate fail in each way it can.
conformance-css-selectors: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/selectors,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-css-selectors.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-css-selectors.sh --controls

conformance-css-cssom: ## Score the declaration object against the pinned WPT pages that touch the CSSOM IDL, list the pages not read, and show the gate fails
# tools/conformance/run-css-cssom.sh: every page of web-platform-tests' css/ that touches the CSSOM IDL (tools/css/extract-wpt-cssom.py) is read: the tests whose every statement is a
# recognized call become a program for the op interpreter (tools/conformance/css_cssom_suite.c) and are scored by tools/conformance/css_cssom_suite.py; every other page or test is a
# line of UNSCORED_CSSOM with its number of tests and its reason, a code of REASON_CODES; tools/conformance/css_ledger.py checks the codes, the census (CENSUS_CSSOM), the partition of
# every test into one class and the pages that SCORED_ELSEWHERE_CSSOM says another gate scores. Every failure is a line of CSS_CSSOM_EXCEPTIONS with a class and a reason; --controls makes the gate fail.
# tools/conformance/run-css-pseudo-apply.sh holds the properties that apply to ::first-line, ::first-letter and ::marker (src/css/css_pseudo_apply.c) to the recorded answers of both browsers.
conformance-css-cssom: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/cssom,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_CSSOM_FLOOR) tools/conformance/run-css-cssom.sh && \
	$(CONFORMANCE_ENV) $(CSS_CSSOM_FLOOR) tools/conformance/run-css-cssom.sh --controls && \
	$(CONFORMANCE_ENV) tools/conformance/run-css-pseudo-apply.sh --controls

conformance-css-atrules: ## Score the at-rule layer against the pinned WPT at-rule parsing vectors
conformance-css-atrules: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-animations,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-css-atrules.sh

conformance-css-conditions: ## Score media queries against the pinned WPT media query tests, and show the gate fails
# tools/conformance/run-css-conditions.sh: the serialization vectors and the reference tests of web-platform-tests' css/mediaqueries (read as data by tools/css/extract-wpt-conditions.py),
# scored by tools/conformance/css_conditions_suite.py. Every failure is a line of CSS_CONDITIONS_EXCEPTIONS with a class and a reason, the pages that are not read are in
# UNSCORED_CONDITIONS, and --controls makes the gate fail in each way it can.
conformance-css-conditions: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/mediaqueries,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_CONDITIONS_FLOOR) tools/conformance/run-css-conditions.sh && \
	$(CONFORMANCE_ENV) $(CSS_CONDITIONS_FLOOR) tools/conformance/run-css-conditions.sh --controls

conformance-css-selector-queries: ## Score the Markup queries against the pinned WPT dom/nodes selector tables, and show the gate fails
# tools/conformance/run-css-selector-queries.sh: the \`validSelectors\`, \`invalidSelectors\` and \`scopedSelectors\` of web-platform-tests' dom/nodes/selectors.js (read as data by
# tools/css/extract-wpt-selectors.py), put through gtext_markup_query_selector_all(), gtext_markup_query_selector() and gtext_markup_matches() on the fixture those pages use, in the
# document, the in-document element, a detached element and a fragment. Every failure is a line of CSS_SELECTOR_DOM_EXCEPTIONS with a class and a reason; --controls makes the gate fail.
conformance-css-selector-queries: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/dom/nodes,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) tools/conformance/run-css-selector-queries.sh && \
	$(CONFORMANCE_ENV) tools/conformance/run-css-selector-queries.sh --controls

conformance-css-property: ## Score the CSS property layer against the pinned WPT property parsing tests, and show the gate fails
conformance-css-property: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-grid/parsing,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_PROPERTY_FLOOR) tools/conformance/run-css-property.sh && \
	$(CONFORMANCE_ENV) $(CSS_PROPERTY_FLOOR) tools/conformance/run-css-property.sh --controls

# The custom property vector gate: the registrations, reftests, cycle tests and must-not-crash pages of web-platform-tests' css-variables and
# css-properties-values-api that are data (tools/css/extract-wpt-variables.py reads them from the checkout pinned in tools/css/WPT_COMMIT; the pages
# it does not read are tools/css/UNEXTRACTED_VARIABLES, with the reason), scored by tools/conformance/css_variables_suite.py with the cascade and the
# computed-value layer of the library run over them. Every failure is listed, in CSS_VARIABLES_EXCEPTIONS when the page's expectation does not bind
# (a class and the sentence of the served draft) and in CSS_VARIABLES_DEFECTS when the library is wrong (an owner, and a ceiling that only goes down). The
# scoring half is in check-conformance-vectors; this target adds the controls (the gate made to fail on purpose, and the library built with a rule undone:
# tools/conformance/CSS_VARIABLES_PLANTS).
CSS_VARIABLES_FLOOR := CSS_VARIABLES_MIN_SCORED=490 CSS_VARIABLES_MAX_DEFECTS=0

conformance-css-variables: ## Score custom properties, substitution and @property against the pinned WPT pages, and show the gate fails
conformance-css-variables: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-variables,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-properties-values-api,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_VARIABLES_FLOOR) tools/conformance/run-css-variables.sh && \
	$(CONFORMANCE_ENV) $(CSS_VARIABLES_FLOOR) tools/conformance/run-css-variables.sh --controls

# The custom function gate: the `<template>` tests of web-platform-tests' css-mixins pages, each the document its page builds, run through the CSSOM document of the library (tools/conformance/run-css-mixins.sh).
# Every failure is listed, in CSS_MIXINS_EXCEPTIONS when the page's expectation does not bind (a class and a quoted sentence of the served draft) and in CSS_MIXINS_DEFECTS when the library is wrong
# (an owner, and a ceiling that only goes down). The pages that are not made of templates are listed with the reason in tools/css/UNEXTRACTED_MIXINS. --controls plants a vector that lies, the lists
# wrong in each way and this library's source with a rule undone (tools/conformance/CSS_MIXINS_PLANTS).
CSS_MIXINS_FLOOR := CSS_MIXINS_MIN_SCORED=235 CSS_MIXINS_MAX_DEFECTS=0

conformance-css-mixins: ## Score custom functions against the pinned css-mixins WPT pages that are made of templates, and show the gate fails
conformance-css-mixins: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-mixins,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/drafts,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_MIXINS_FLOOR) tools/conformance/run-css-mixins.sh && \
	$(CONFORMANCE_ENV) $(CSS_MIXINS_FLOOR) tools/conformance/run-css-mixins.sh --controls

conformance-css-syntax: ## Score CSS Syntax against the pinned css-parsing-tests and WPT css-syntax vectors, and show the gate fails
conformance-css-syntax: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/css-parsing-tests,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-syntax,tools/css/fetch.sh)
	@$(CONFORMANCE_ENV) $(CSS_SYNTAX_FLOOR) tools/conformance/run-css-syntax.sh && \
	$(CONFORMANCE_ENV) $(CSS_SYNTAX_FLOOR) tools/conformance/run-css-syntax.sh --controls

# The vector gates of the XML parser, the HTML tokenizer, the HTML tree builder and the HTML serializer, in `make test`.
# Measured 2026-10-12 on the development machine: the XML suite 24 s, the tokenizer 28 s (its controls
# included), the tree vectors 20 s, together under two minutes. What stays out of `make test` is the tree
# gate's controls (`conformance-html-tree`, about five minutes: it builds and runs 130 planted defects) and
# the oracle. The vectors are not tracked: with them absent REQUIRE_DATA fails the gate and names
# tools/html/fetch.sh or tools/xml/fetch.sh, as for every gate that reads third_party/. Dropping it is
# `make test TEST_GATES='$(filter-out check-conformance-vectors,$(ALL_TEST_GATES))'`.
check-conformance-vectors: ## The XML, HTML tokenizer, HTML tree, HTML serializer and CSS Syntax vector gates (no controls), part of make test
check-conformance-vectors: $(CONFORMANCE_LIB)
	@$(call REQUIRE_DATA,$(XML_DATA_DIR)/xmlconf,tools/xml/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/css-parsing-tests,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-syntax,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-values,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-color/parsing,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-grid/parsing,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-variables,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-properties-values-api,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/selectors,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/dom/nodes,tools/css/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/tokenizer,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/serializer,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/html5lib-tests/encoding,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(CONFORMANCE_ENV) XMLCONF_MIN_SCORED_10=1400 XMLCONF_MIN_SCORED_11=220 $(XML_ROUNDTRIP_FLOORS) XMLCONF_MAX_ROUNDTRIP_REFUSED=22 XMLCONF_MAX_ENTITY=103 XMLCONF_MAX_DECLINED=0 tools/conformance/run-xml.sh
	@$(CONFORMANCE_ENV) HTML_TOKENIZER_MIN_SCORED=7000 tools/conformance/run-html-tokenizer.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-html-tree.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-html-encoding.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-html-serializer.sh
	@$(CONFORMANCE_ENV) $(CSS_SYNTAX_FLOOR) tools/conformance/run-css-syntax.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-css-values.sh
	@$(CONFORMANCE_ENV) $(CSS_PROPERTY_FLOOR) tools/conformance/run-css-property.sh
	@$(CONFORMANCE_ENV) $(CSS_VARIABLES_FLOOR) tools/conformance/run-css-variables.sh
	@$(CONFORMANCE_ENV) $(CSS_MIXINS_FLOOR) tools/conformance/run-css-mixins.sh
	@$(CONFORMANCE_ENV) $(CSS_COMPUTED_FLOOR) tools/conformance/run-css-computed.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-css-selectors.sh
	@$(CONFORMANCE_ENV) tools/conformance/run-css-selector-queries.sh

conformance-jsonpath: ## Score JSONPath against the compliance test suite (clones it on first use)
conformance-jsonpath: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-jsonpath.sh

conformance-toml: ## Score the TOML parser against toml-test (clones it on first use)
conformance-toml: $(CONFORMANCE_LIB)
	@$(ORACLE_ENV) $(CONFORMANCE_ENV) TOML_MIN=100 \
		tools/conformance/run-toml.sh

conformance-toml-next: ## Score the TOML parser against toml-test's 1.1.0 list
# The other arm of GTEXT_TOML_Parse_Options::version, scored the same way and to
# the same floor. Both targets also run the suite's `crossed` mode, and what
# that adds was measured rather than argued: of eight planted defects the two
# manifests' ordinary rows caught five, crossed caught six, and one of its six
# - a lone carriage return admitted at 1.0.0, which is 1.0.0's prose read in
# place of its ABNF - was seen by no other corpus channel at all, because both
# cases for it sit in the 1.1.0 list and in neither 1.0.0 list. Two further
# defects were invisible to the corpus in every mode and are pinned in
# tests/test-toml-version.cpp; that file's header has the table.
conformance-toml-next: $(CONFORMANCE_LIB)
	@$(ORACLE_ENV) $(CONFORMANCE_ENV) TOML_SUITE_VERSION=1.1.0 \
		TOML_MIN=100 tools/conformance/run-toml.sh

UCD_VERSION := $(shell cat tools/idna/UCD_VERSION 2>/dev/null)
UCD_DIR := third_party/ucd/$(UCD_VERSION)
IDNA_TABLES := src/idna/tables
# UTS #46's mapping table is not part of the UCD and is published on its own
# schedule, so it has its own pin. Both pins are 17.0.0. They answer different
# questions; tools/idna/fetch.sh says why at length.
COMMA := ,
IDNA_MAPPING_VERSION := $(shell cat tools/idna/IDNA_MAPPING_VERSION 2>/dev/null)
IDNA_MAPPING_DIR := third_party/idna/$(IDNA_MAPPING_VERSION)
METASCHEMA_DIR := third_party/json-schema
METASCHEMA_SRC := src/json/metaschema

# The JSON5 identifier and whitespace tables used to be generated here and
# committed, and a gate diffed them against the generator's output so that they
# could not drift from the pinned UCD.  They are gone: the lexer asks
# ghoti.io-unicode for ID_Start, ID_Continue and General_Category, so there is
# no committed copy left to drift.
#
# The hazard that replaces it is a version skew.  Two UCD versions are now in
# play - the one this library pins for IDNA's own tables, in
# tools/idna/UCD_VERSION, and the one the unicode library was generated from -
# and a JSON5 document whose names are decided by one while IDNA's validity is
# decided by the other is a library that disagrees with itself about which
# characters exist.
#
# This gate asks the **linked library**, because a pin file says what a
# repository intends and a build can still have resolved an older unicode from
# an older prefix.
check-ucd-pin: ## Fail if the linked unicode library's UCD version is not the one pinned here
check-ucd-pin: $(APP_DIR)/$(TARGET)
	@tmp=$$(mktemp -d) || exit 1; \
	trap 'rm -rf "$$tmp"' EXIT; \
	printf '#include <stdio.h>\n#include <ghoti.io/unicode/char.h>\nint main(void){printf("%%s\\n",guni_ucd_version());return 0;}\n' > "$$tmp/ask.c"; \
	if ! $(CC) -o "$$tmp/ask" "$$tmp/ask.c" $(UNICODE_CFLAGS) $(UNICODE_LIBS) \
			$(patsubst -L%,-Wl$(COMMA)-rpath$(COMMA)%,$(filter -L%,$(UNICODE_LIBS))) \
			2>"$$tmp/err"; then \
		printf "\033[0;31m\n### Could not ask ghoti.io-unicode for its UCD version ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	theirs=$$("$$tmp/ask") || exit 1; \
	if [ "$$theirs" != "$(UCD_VERSION)" ]; then \
		printf "\033[0;31m\n### Two UCD versions in one library ###\033[0m\n" >&2; \
		printf "ghoti.io-unicode was generated from UCD %s\n" "$$theirs" >&2; \
		printf "tools/idna/UCD_VERSION pins %s\n" "$(UCD_VERSION)" >&2; \
		printf "\nJSON5 names and JSON5 whitespace are decided by the first; IDNA2008\n" >&2; \
		printf "validity and UTS #46 mapping by the second. Move this library's pin\n" >&2; \
		printf "and regenerate (tools/idna/fetch.sh && tools/idna/gen_tables.py &&\n" >&2; \
		printf "tools/idna/gen_uts46.py), or build against a unicode that matches.\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mOne UCD version: ghoti.io-unicode and tools/idna/UCD_VERSION both say $$theirs.\033[0m\n"

check-idna-tables: ## Fail if the committed IDNA tables are not what the generator produces
	@$(REQUIRE_PYTHON3); \
	if ! python3 tools/idna/test_gen.py >/dev/null 2>&1; then \
		printf "\033[0;31m\n### The IDNA generator's own tests fail ###\033[0m\n" >&2; \
		python3 tools/idna/test_gen.py >&2 || true; \
		exit 1; \
	fi; \
	$(call REQUIRE_DATA,$(UCD_DIR),tools/idna/fetch.sh); \
	tmp=$$(mktemp -d) || exit 1; \
	trap 'rm -rf "$$tmp"' EXIT; \
	mkdir -p "$$tmp/out"; \
	cp $(IDNA_TABLES)/tables_internal.h "$$tmp/out/"; \
	if ! python3 tools/idna/gen_tables.py --out "$$tmp/out" >/dev/null 2>"$$tmp/err"; then \
		printf "\033[0;31m\n### The IDNA generator failed ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	$(call REQUIRE_DATA,$(IDNA_MAPPING_DIR),tools/idna/fetch.sh); \
	if ! python3 tools/idna/gen_uts46.py --out "$$tmp/out" >/dev/null 2>"$$tmp/err"; then \
		printf "\033[0;31m\n### The UTS #46 generator failed ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	if ! diff -ru $(IDNA_TABLES) "$$tmp/out" >"$$tmp/diff" 2>&1; then \
		printf "\033[0;31m\n### The committed IDNA tables are stale ###\033[0m\n" >&2; \
		head -40 "$$tmp/diff" >&2; \
		printf "\nThe table under $(IDNA_TABLES) is committed so that a build needs\n" >&2; \
		printf "neither the network nor Python, which means it can drift from the\n" >&2; \
		printf "generator that is supposed to produce it. Regenerate with:\n" >&2; \
		printf "  tools/idna/gen_tables.py\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mIDNA tables are byte-identical to the generators' output (UCD $(UCD_VERSION), IDNA mapping $(IDNA_MAPPING_VERSION)).\033[0m\n"

# The named character reference table is generated from the WHATWG entities.json
# and committed, so a build needs neither the network nor Python.  Without this
# gate the committed table can drift from the generator that is supposed to
# produce it, and from the pinned data the generator reads; the generator
# checks the data against its hash itself, so a changed entities.json fails
# here rather than regenerating quietly.
HTML_DATA_DIR := third_party/html
HTML_TABLES := src/html/tables

# The vocabulary and XHTML-writer tests read third-party data (the html5lib
# serializer vectors, the web-platform-tests tree-construction vectors, the W3C
# XML suite) and FAIL without it. A test that skipped would report green having
# compared nothing, so the absent case is a gate failure with the fetch command,
# in the same place as every other gate that needs fetched data.
check-xhtml-test-data: ## Fail, with the fetch command, if the data the XHTML tests read is not here
	@$(call REQUIRE_DATA,third_party/html/html5lib-tests/serializer,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,third_party/html/wpt/html/syntax/parsing/resources,tools/html/fetch.sh)
	@$(call REQUIRE_DATA,third_party/xml/xmlconf,tools/xml/fetch.sh)

# The SVG/MathML name tables of foreign content are kept by hand in several sources. tools/html/foreign_tables.txt
# is the one transcription of the standard's tables; the checker reads every other copy and fails on any
# difference in either direction (feDropShadow was once missing from all but one).
check-foreign-tables: ## Fail if a copy of the SVG/MathML foreign-content name tables differs from tools/html/foreign_tables.txt
	@$(call REQUIRE_PYTHON3)
	@python3 tools/html/check-foreign-tables.py

check-html-tables: ## Fail if the committed HTML character reference table is not what the generator produces
	@$(REQUIRE_PYTHON3); \
	if [ ! -s $(HTML_DATA_DIR)/entities.json ]; then \
		$(call REQUIRE_DATA,$(HTML_DATA_DIR),tools/html/fetch.sh); \
	fi; \
	tmp=$$(mktemp -d) || exit 1; \
	trap 'rm -rf "$$tmp"' EXIT; \
	mkdir -p "$$tmp/out"; \
	if ! python3 tools/html/gen_charrefs.py --out "$$tmp/out" >/dev/null 2>"$$tmp/err"; then \
		printf "\033[0;31m\n### The HTML table generator failed ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	if ! diff -ru $(HTML_TABLES) "$$tmp/out" >"$$tmp/diff" 2>&1; then \
		printf "\033[0;31m\n### The committed HTML character reference table is stale ###\033[0m\n" >&2; \
		head -40 "$$tmp/diff" >&2; \
		printf "\nThe table under $(HTML_TABLES) is committed so that a build needs\n" >&2; \
		printf "neither the network nor Python. Regenerate with:\n" >&2; \
		printf "  tools/html/gen_charrefs.py\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mThe HTML character reference table is byte-identical to the generator's output ($$(sed -n 's/^const size_t gtext_html_charref_count = \([0-9]*\);/\1/p' $(HTML_TABLES)/charref_table.c) names).\033[0m\n"

# The Encoding Standard's tables (the label table, the names, the single-byte indexes) are generated from the pinned
# encodings.json and indexes.json and committed, so a build needs neither the network nor Python. This is the same
# gate as check-html-tables, and fails, not skips, without the data: the generator checks both files against their
# hashes (tools/encoding/ENCODINGS_SHA256 and INDEXES_SHA256) itself, so a changed file fails here rather than
# regenerating quietly, and it checks the public GTEXT_Encoding enum against the standard's list.
ENCODING_DATA_DIR := third_party/encoding
ENCODING_TABLES := src/encoding/tables

check-encoding-tables: ## Fail if the committed Encoding Standard tables are not what the generator produces
	@$(REQUIRE_PYTHON3); \
	if [ ! -s $(ENCODING_DATA_DIR)/encodings.json ] || [ ! -s $(ENCODING_DATA_DIR)/indexes.json ]; then \
		printf "\033[0;31m\n\#\#\# $@: $(ENCODING_DATA_DIR)/encodings.json or indexes.json is not here \#\#\#\033[0m\n" >&2; \
		printf "\nThis gate compares committed output against the data it was generated from.\n" >&2; \
		printf "Nothing under third_party/ is tracked; fetch it with:\n\n  tools/encoding/fetch.sh\n\n" >&2; \
		exit 1; \
	fi; \
	python3 tools/encoding/test_gen_tables.py $(ENCODING_DATA_DIR)/indexes.json || exit 1; \
	tmp=$$(mktemp -d) || exit 1; \
	trap 'rm -rf "$$tmp"' EXIT; \
	mkdir -p "$$tmp/out"; \
	if ! python3 tools/encoding/gen_tables.py --out "$$tmp/out" >"$$tmp/log" 2>"$$tmp/err"; then \
		printf "\033[0;31m\n### The Encoding table generator failed ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	if ! diff -ru $(ENCODING_TABLES) "$$tmp/out" >"$$tmp/diff" 2>&1; then \
		printf "\033[0;31m\n### The committed Encoding Standard tables are stale ###\033[0m\n" >&2; \
		head -40 "$$tmp/diff" >&2; \
		printf "\nThe tables under $(ENCODING_TABLES) are committed so that a build needs\n" >&2; \
		printf "neither the network nor Python. Regenerate with:\n" >&2; \
		printf "  tools/encoding/gen_tables.py\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mThe Encoding Standard tables are byte-identical to the generator's output ($$(cat "$$tmp/log")).\033[0m\n"

# ---------------------------------------------------------------------------
# Oracles
#
# Both references this library compares against used to be "whatever is
# installed": CPython's unicodedata for NFC, and python-idna for the derived
# IDNA property. tools/oracle/ pins them - see containers/IMAGES for what each
# one is and why that version - and every gate below reaches its reference
# through tools/oracle/oracle_run.py, which resolves the pin, prints what
# answered, and fails rather than skipping when GHOTI_ORACLE_REQUIRED=1.
#
# GHOTI_ORACLE_MODE=host runs this machine's own tools instead. It is an escape
# hatch for a machine with no container engine, it says `unpinned` in the line
# it prints, and it names the pin it is not.
ORACLE_ENGINE ?= $(if $(GHOTI_CONTAINER_ENGINE),$(GHOTI_CONTAINER_ENGINE),docker)
# ORACLE_REQUIRED is the fail-closed half, and 1 is the suite's default: an
# unreachable reference is an error naming what is missing, rather than a skip.
# It matters more here than the word "default" suggests. Both oracle gates are
# in TEST_GATES, and four gates in this repository spent their whole lives
# exiting 0 because they answered "is python3 on PATH" instead of "can this gate
# reach its reference". python3 has always been on PATH on this machine; the
# reference it reached was two Unicode releases from the tables it was checking.
#
#   make test ORACLE_MODE=host       this machine's own tools, printed as unpinned
#   make check-idna-oracle ORACLE_REQUIRED=0   decline loudly, exit 0
#
# GHOTI_ORACLE_GATE carries the target name so that an unreachable reference
# prints the same per-gate opt-out as a missing python3 or a missing UCD.
ORACLE_MODE ?= container
ORACLE_REQUIRED ?= 1
# Recursive, not simple: `$@` in a `:=` assignment expands where there is no
# target and lands as the empty string, which is how the first version of this
# printed no opt-out at all. The flag only means anything if it is expanded in
# the recipe.
ORACLE_ENV = GHOTI_ORACLE_MODE=$(ORACLE_MODE) \
	GHOTI_ORACLE_REQUIRED=$(ORACLE_REQUIRED) GHOTI_ORACLE_GATE=$@
ORACLE_RUN = $(ORACLE_ENV) python3 tools/oracle/oracle_run.py
ORACLE_IMAGES := tools/oracle/containers

check-encoding-oracle: ## Run the Encoding Standard's own tests and compare the codecs with Node's and Python's, and show the gates fail when they should
# One pinned image (containers/IMAGES, `encoding`: the html image, asked about Node, its ICU and Python), two gates, one script
# (tools/oracle/run-encoding-oracle.sh; its header says what each compares, and documentation/formats/encoding.md, "Measured", has the numbers):
#
#   tools/oracle/encoding_wpt.py    the web-platform-tests `encoding/` suite run in Node against this library through a pair of named pipes.
#   tools/oracle/encoding_diff.py   the library against Node's TextDecoder/TextEncoder and CPython's codecs. Every difference is explained by indexes.json and
#                                   encodings.json and is a line of tools/oracle/encoding_divergences.txt.
#
# **Both are then made to fail.** `run-encoding-oracle.sh --controls` corrupts the runner's bridge, the counts, the differential's answers, the list and the
# standard's data, and compiles this library's sources with one rule undone for each line of tools/oracle/ENCODING_ORACLE_PLANTS, and requires that a gate
# fails with a heading each time. `--control NAME` runs one. ENCODING_ORACLE_COUNT, _SEED and _FATAL_STRIDE size and seed the generated part (a hunt: the lists
# describe the default). The default run takes about half an hour with the multi-byte populations (every sequence of one to three bytes and the stratified ones
# of four, against Node, Python and two models), the controls longer. **Run it under a memory cap** (about 6 GB, as for any heavy
# run), in the foreground in chunks if the tool that runs it has a time limit: `tools/oracle/run-encoding-oracle.sh --diff --
# --mb-only NAME` is one encoding of the multi-byte populations, `--wpt` the standard's suite, `--control NAME` one control; or, for the whole thing at once,
# a build host of its own (a job of its own, with its own prefix). Outside TEST_GATES, like every gate here that consults an oracle.
check-encoding-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(ENCODING_DATA_DIR)/wpt/encoding,tools/encoding/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-encoding-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-encoding-oracle.sh --controls

check-encoding-fuzz-plants: ## Plant a defect in a copy of the library and show the Encoding fuzzer finds it
# The same check as check-html-fuzz-plants, for tests/fuzz/fuzz_encoding.cpp: tools/encoding/plant-fuzz.py copies this tree to a scratch directory, edits one
# line of src/encoding/ there, and runs the harness for FUZZ_TIME seconds (or replays a recorded reproducer); it must stop with a report, and an unedited copy must
# not. Needs clang, the dependencies on PREFIX, and about a minute a plant. Outside TEST_GATES: it builds and runs a fuzzer.
check-encoding-fuzz-plants:
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" python3 tools/encoding/plant-fuzz.py --time $(FUZZ_TIME)

check-markup-fuzz-plants: ## Plant a defect in a copy of the library and show the markup tree fuzzer finds it
# The same check as check-encoding-fuzz-plants, for tests/fuzz/fuzz_markup_tree.cpp: tools/markup/plant-fuzz.py copies this tree to a scratch directory,
# edits one place of src/markup/ there, builds the harness and replays the seed of tests/fuzz/corpus/markup-tree that shows the defect (searching for
# FUZZ_TIME seconds only if that seed has gone stale); it must stop with a report, and an unedited copy must be silent over every seed. Needs clang, the
# dependencies on PREFIX, and about a minute a plant. Outside TEST_GATES: it builds and runs a fuzzer. tools/check-fuzz-plant-anchors.py (in make test)
# checks that each plant's text is still in its file.
check-markup-fuzz-plants:
	@$(REQUIRE_PYTHON3); \
	PREFIX="$(PREFIX)" python3 tools/markup/plant-fuzz.py --time $(FUZZ_TIME)

check-encoding-unit-plants: ## Plant each defect of the Encoding plant lists in the sources and show a unit test finds it
# tools/encoding/plant-unit.py compiles the source of src/encoding/ with one rule undone (the lines of tools/oracle/ENCODING_ORACLE_PLANTS, the differential's controls, and of
# tools/encoding/UNIT_PLANTS, the defects only a unit test can see) into the unit test programs, cheapest first, and requires that one fail. Outside TEST_GATES: it compiles
# and links the programs for each plant (the lines of the two lists, `wc -l`), a quarter of a minute apiece, after one run of the unmutated programs, which must pass.
# Run it under a memory cap, in chunks of plants (`NAME...` on tools/encoding/plant-unit.py) if the tool that runs it has a time limit.
check-encoding-unit-plants: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(CONFORMANCE_ENV) python3 tools/encoding/plant-unit.py

check-ini-sweep-plants: ## Plant each defect of tools/ini/INI_SWEEP_PLANTS in the INI sources and show the sweep of the writer, or the unit tests, fail on it
# tools/ini/plant-sweep.py compiles the source of src/ini/ with one rule undone (the lines of tools/ini/INI_SWEEP_PLANTS: the writer's, the document model's, the value codec's and
# the reader's rules, most of them what the fuzzer of the writer found one round at a time) into tests/test-ini-sweep.cpp and requires that the sweep fail, or else the module's unit
# tests, which run after it for a rule only a test of a decoding sees. The unmutated programs run first and must pass. Outside TEST_GATES: it compiles and links the programs for each
# plant (about twenty seconds apiece); check-plant-anchors, which is in them, keeps every anchor applying.
check-ini-sweep-plants: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(CONFORMANCE_ENV) python3 tools/ini/plant-sweep.py

check-encoding-transcription: ## Fail if a number of the multi-byte handlers is not the standard's, or the standard names one the handlers lack
# tools/encoding/check-transcription.py reads the standard's source at the pinned commit (third_party/encoding/encoding.bs, tools/encoding/fetch.sh) and compares the
# numbers of each multi-byte encoding's algorithm with those of its handlers in src/encoding/encoding_cjk.c, then misreads each shared number by one and requires
# that it be found. It is the one check of the transcription that does not go through the models, which were written from the same reading as the handlers.
check-encoding-transcription:
	@$(REQUIRE_PYTHON3); \
	if [ ! -s $(ENCODING_DATA_DIR)/encoding.bs ]; then \
		printf "\033[0;31m\n\#\#\# $@: $(ENCODING_DATA_DIR)/encoding.bs is not here \#\#\#\033[0m\n\nFetch it:\n\n  tools/encoding/fetch.sh\n\n" >&2; \
		exit 1; \
	fi; \
	python3 tools/encoding/check-transcription.py

check-oracle-env: ## Fail if the oracle pin table or the code reading it has rotted
# In TEST_GATES, unlike every gate that consults an oracle, because it needs no
# engine, no reference and no build - only the committed table and the module
# that parses it. It is also the only thing that ties the oracle pins to
# tools/idna/UCD_VERSION: raising the UCD pin without raising the idna pin puts
# the reference back behind the tables it checks, which is the state that gate
# spent today climbing out of.
	@$(REQUIRE_PYTHON3); \
	python3 tools/oracle/check_oracle_env.py

oracle-version: ## Resolve every oracle pin and print what answered
	@$(REQUIRE_PYTHON3); \
	python3 tools/oracle/oracle_env.py

oracle-images: ## Build the oracle images that are made here rather than pulled
# Two references need building rather than pulling. `python-idna` vendors its own
# UCD tables, so the version of the package *is* the version of the data and no
# stock image carries the one this library needs; `toml++` is a single header with
# a compile-time switch, and no image carries that either. The stock CPython
# images are pulled on demand by oracle_env.py.
#
# The tag comes from containers/IMAGES, which is the same place oracle_env.py
# reads it, so an image built here cannot be tagged with a version the pin does
# not name. It used to be derived from the directory's requirements.txt, which
# was a second place the version lived and only worked for a reference installed
# by pip.
	@set -e; \
	for dir in $(ORACLE_IMAGES)/*/; do \
		[ -f "$$dir/Dockerfile" ] || continue; \
		name=$$(basename "$$dir"); \
		image=$$(awk -F'\t' -v n="localhost/ghoti-text-oracle-$$name:" \
			'!/^#/ && NF >= 3 && index($$2, n) == 1 { print $$2 }' \
			$(ORACLE_IMAGES)/IMAGES | head -1); \
		[ -n "$$image" ] || { printf "%s has a Dockerfile and no built-here line in containers/IMAGES, so nothing says what to tag it\n" "$$name" >&2; exit 1; }; \
		tag=$${image%@*}; \
		printf "\033[0;36mbuilding %s\033[0m\n" "$$image"; \
		$(ORACLE_ENGINE) build -t "$$tag" "$$dir"; \
	done; \
	printf "\033[0;32mOracle images built. 'make oracle-version' checks them against IMAGES.\033[0m\n"

oracle-clean: ## Remove the oracle images built here, leaving the pulled ones
	@$(ORACLE_ENGINE) images --format '{{.Repository}}:{{.Tag}}' \
		| grep '^localhost/ghoti-text-oracle-' \
		| xargs -r $(ORACLE_ENGINE) rmi

check-idna-oracle: ## Compare the derived IDNA property against a pinned independent implementation
# The one gate here whose pin changed an answer rather than only making it
# reproducible. python-idna vendors its own generated tables, so the package
# version *is* the data version and no interpreter could have moved it: Debian
# packages 3.10, whose tables are UCD 15.1.0 against this library's 17.0.0, and
# that gap was 925 codepoints this library assigns, the reference does not, and
# both call DISALLOWED - so a DISALLOWED of ours that should have been PVALID
# agreed with the reference's ignorance and passed. Against the pinned 3.19,
# whose tables are 17.0.0, the comparison covers all 299,382 assigned codepoints
# and that bucket has no members.
#
# The host `import idna` check is gone because it asked the wrong question. Any
# idna satisfied it; what this gate needs is one whose tables are the pinned
# UCD, and oracle_env.py is what can tell the difference.
# The build container records this gate and does not start its reference.
# install.sh runs the recorded line on the host.
check-idna-oracle:
	@set -e; \
	if [ -n "$$GHOTI_BUILD_CONTAINER" ]; then \
		printf '%s\n' 'text check-idna-oracle' >> "$$GHOTI_ORACLE_GATES"; \
	else \
		$(REQUIRE_PYTHON3); \
		$(call REQUIRE_DATA,$(UCD_DIR),tools/idna/fetch.sh); \
		$(ORACLE_RUN) idna -- python3 tools/oracle/idna_diff.py; \
	fi

check-nfc-oracle: ## Compare this library's NFC against a pinned CPython's, over every sequence
# CPython's unicodedata is a normaliser written by other people from the same
# annex, and a wrong one here is not visible from outside: a missed composition
# exclusion or an unstable canonical sort produces a normaliser that is right
# about almost every string. The driver links the archive, so this needs a
# build - and that is why only the *reference* half runs in the image.
#
# The gating pin carries UCD 16.0.0 against these tables' 17.0.0, so the skew is
# stated rather than closed. Measured before the conversion: over the 3,412,112
# sequences the host's 15.1.0 could answer, UCD 15.1.0, 16.0.0 and 17.0.0 return
# identical NFC, so moving off the host buys coverage and reproducibility and
# corrects nothing. check-nfc-oracle-strict below is where the skew goes away.
# The archive is built in the container. The driver is too: nfc_diff.py
# writes it under the build directory while GHOTI_BUILD_CONTAINER is set,
# and does not start the reference. GHOTI_ORACLE_REPLAY drops the archive
# prerequisite so the host does not compile it, then runs the comparison
# against the driver the container left behind.
ifeq ($(GHOTI_ORACLE_REPLAY),1)
check-nfc-oracle:
else
check-nfc-oracle: $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
endif
	@set -e; \
	if [ -n "$$GHOTI_BUILD_CONTAINER" ]; then \
		$(REQUIRE_PYTHON3); \
		UNICODE_PC="$(UNICODE_PC)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" \
			python3 tools/oracle/nfc_diff.py; \
		printf '%s\n' 'text check-nfc-oracle' >> "$$GHOTI_ORACLE_GATES"; \
	else \
		$(REQUIRE_PYTHON3); \
		$(call REQUIRE_DATA,$(UCD_DIR),tools/idna/fetch.sh); \
		LD_LIBRARY_PATH="$(LIB_INSTALL_PATH)/$(SUITE)$${LD_LIBRARY_PATH:+:$$LD_LIBRARY_PATH}" \
		UNICODE_PC="$(UNICODE_PC)" ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" \
			$(ORACLE_RUN) python -- python3 tools/oracle/nfc_diff.py; \
	fi

check-nfc-oracle-strict: ## The NFC oracle against a UCD-matched CPython, where a disagreement is a defect
# Deliberately outside TEST_GATES. The only pin whose UCD equals this library's
# is a release candidate, and gating on one of those is not something to do -
# but a matched reference is the only configuration in which a disagreement is
# necessarily a defect rather than a finding to read, and it is the only one
# with no skipped-for-age bucket at all. It also compares 184,690 more sequences
# than the gating pin, which is the whole of what the skew costs: the remaining
# 814,730 skips are codepoints 17.0.0 does not assign either, so no reference
# reaches them and this gate cannot pass 81.5% coverage at any version.
#
# When CPython 3.15.0 is released the python pin moves to it and the two gates
# converge; until then this is the one to run by hand after touching NFC.
check-nfc-oracle-strict: $(APP_DIR)/$(STATIC_TARGET) | $(APP_DIR)/$(TARGET)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(UCD_DIR),tools/idna/fetch.sh); \
	ARCHIVE="$(APP_DIR)/$(STATIC_TARGET)" \
		GHOTI_ORACLE_ALIAS=python=python-next \
		$(ORACLE_RUN) python -- python3 tools/oracle/nfc_diff.py --strict

check-toml-oracle: ## Compare the TOML reader against a pinned tomllib, over generated documents
# The third thing. The fuzzers check this library against itself - two of its own
# readers, and its writer against its reader - and toml-test is the only place a
# second implementation appears, holding the cases somebody chose.
# tools/oracle/toml_gen.py generates documents nobody chose, valid v1.0.0 by
# construction, with the spelling varying independently of the value.
#
# TOML_ORACLE_COUNT sets how many (3,000 by default) and TOML_ORACLE_SEED where
# to start, so a disagreement is reproducible from the seed the gate prints.
#
# Outside TEST_GATES, like every gate that consults an oracle: it needs a
# container engine and a pull.
check-toml-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-toml-oracle.sh

check-toml-1-1-oracle: ## Compare the v1.1.0 reader against toml++'s unreleased set
# The only second reader there is for the v1.1.0 draft, and it is not a v1.1.0
# implementation: toml++'s `TOML_ENABLE_UNRELEASED_FEATURES` is its own
# cherry-pick from the TOML master branch and issue list, overlapping v1.1.0's
# four relaxations this library implements and adding two v1.1.0 does not have.
# tools/oracle/toml_1_1_diff.py carries that list by name and generates only the
# overlap, and it fails rather than passing if a run did not reach all five
# spellings (four items; the inline-table one is two independent choices).
#
# Needs the built-here image: make oracle-images.
check-toml-1-1-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-toml-1-1-oracle.sh

check-xml-oracle: ## Compare the XML parser against libxml2 and expat, and show the gate fails when it should
# Two references in one pinned image (containers/xml), and they share no code: libxml2
# with recovery off, and expat with and without namespace processing. Every input is
# scored, the refused ones included - the W3C suite's not-well-formed half, its valid and
# invalid halves (asked only whether they are well-formed), and a generated set (mostly
# refused: about 6% is accepted, and the run fails if that drifts out of 3-30%) - and every disagreement is a line of
# tools/oracle/xml_disagreements.txt with a class and a reason. The run fails on an
# unlisted disagreement, on a listed one that has gone, and on one whose signature has
# changed, so neither a new defect nor a stale excuse can sit behind an old entry.
#
# **It is then made to fail.** `run-xml-oracle.sh --controls` corrupts our answers seven
# ways (a verdict flipped, an attribute dropped, a character changed, whitespace lost, an
# empty list, a stale entry, a changed signature) and requires the gate to exit 3 with the
# heading and the kind of difference for each; a gate whose assertion no longer reaches its subject prints the same clean line as
# one that passes, and this repository has met that more than once.
#
# XML_ORACLE_COUNT and XML_ORACLE_SEED size and seed the generated part. Outside
# TEST_GATES, like every gate here that consults an oracle.
check-xml-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-xml-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-xml-oracle.sh --controls

check-css-oracle: ## Compare CSS Syntax against tinycss2, cssparser and csstree, and show the gate fails when it should
# tools/oracle/run-css-oracle.sh (its header says what is compared; documentation/formats/css.md, "Tested scope", has the
# numbers): the default population of tools/oracle/css_gen.py, 20,000 generated items besides the css-parsing-tests and
# WPT inputs, put to the three references in the pinned image (containers/css) and to this library; every divergence is
# of a class of tools/oracle/css_divergences.txt (an experiment, css_classes.py) or fails the run. The controls then
# corrupt what the library says, tamper with the list and plant a defect in the decoder, stream, tokenizer, parser,
# serializer and number conversion, and require the gate to fail for each. Outside TEST_GATES, like every gate that
# consults an oracle: it needs a container engine and the image (make oracle-images). A hunt: CSS_ORACLE_COUNT and
# CSS_ORACLE_SEED, in chunks on the build host.
check-css-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/css-parsing-tests,tools/css/fetch.sh); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/css-syntax,tools/css/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-oracle.sh --controls

check-html-oracle: ## Prove the HTML references on the standard's vectors, then check the XHTML write mode against them
# Two references in one pinned image (containers/html): html5lib 1.1 and parse5 8.0.1, which
# share no code. Two gates, in this order, because the second is only as good as the first:
#
#   tools/oracle/html_vectors.py   every tree-construction vector of the pinned web-platform-tests
#                                  tree that does not need script to run is put to both
#                                  references; each must reproduce the expected tree, or be a line
#                                  of tools/oracle/html_deviations.txt (an unlisted, a stale and a
#                                  changed entry each fail).
#   tools/oracle/html_diff.py      trees written with the `xhtml` mode - 4000 generated, the W3C XML
#                                  suite, the expected trees of the vectors above - are read by both
#                                  references and held to the tree that was written, under
#                                  html_equivalent (tools/oracle/html_equivalent.h, the same file
#                                  tests/test-xhtml-writer.cpp uses). A tree with no hazards that an
#                                  HTML parser reads differently fails the run. A divergence on a tree
#                                  with hazards is a line of tools/oracle/html_divergences.txt.
#
# **Both are then made to fail.** `run-html-oracle.sh --controls` corrupts the vectors and the
# references' answers, corrupts the writer's output five ways, and compiles the writer with four of
# the repairs this differential led to undone, and requires the gate to exit 3 with the right
# heading each time.
#
#   tools/oracle/html_tree_diff.py the HTML tree builder (src/html/html_tree*.c) against the same two
#                                  references, over the vectors it parses, generated and mutated
#                                  documents restricted to the constructs it implements, and the
#                                  hand-chosen cases of tools/conformance/html_tree_extra.dat (which
#                                  html_tree_extra_check.py asks the references again). Every divergence
#                                  is a line of tools/oracle/html_tree_divergences.txt.
#   (the HTML tokenizer's differential, html_tokenizer_diff.py, runs in the same script.)
#
# The controls also compile the tree builder with 14 rules undone, and corrupt its answer, the list
# and the extra cases.
#
# HTML_ORACLE_COUNT and HTML_ORACLE_SEED size and seed the generated part (a hunt: the
# list describes the default; the tree builder's are HTML_TREE_ORACLE_COUNT and
# HTML_TREE_ORACLE_SEED). Outside TEST_GATES, like every gate here that consults an
# oracle. Needs the built-here image: make oracle-images.
check-html-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,third_party/html/wpt/html/syntax/parsing/resources,tools/html/fetch.sh); \
	$(call REQUIRE_DATA,third_party/xml/xmlconf,tools/xml/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-oracle.sh --controls

# tools/oracle/run-css-style-oracle.sh (its header says what is compared; tools/oracle/css_style_diff.py says what a divergence is). The computed style of the
# elements of a population of documents (the SVG fixtures of tests/data/css/svg, the values of the web-platform-tests' vectors, presentation attributes on SVG
# elements, and generated trees of HTML and SVG elements with `style` and presentation attributes, inside an element with `display: none`), asked of this library
# (gtext_css_style_compute()) and of Chromium and Firefox (`getComputedStyle()`), in both color schemes and a 1280 by 800 viewport, with the font metrics measured in
# Chromium. Every divergence is a line of tools/oracle/css_style_divergences.txt with a class and a reason, and a witness asked again on every run; the run fails on
# an unlisted divergence, one that is gone, one whose count has changed, a witness or a control that does not hold, and more entries of class `ours` than the ceiling
# (CSS_STYLE_ORACLE_MAX_OURS, which ends at 0). **It is then made to fail** (`--controls`): an answer of this library and of an engine changed, the list and the
# witnesses tampered with, and the library built with one rule undone in each layer (tools/oracle/CSS_STYLE_PLANTS). Outside TEST_GATES: it needs the image and a
# container engine, which `make test` does not.
CSS_STYLE_ORACLE_CEILING := CSS_STYLE_ORACLE_MAX_OURS=0

check-css-style-oracle: ## Compare the computed style of an element against Chromium and Firefox, and show the gate fails when it should
check-css-style-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) $(CSS_STYLE_ORACLE_CEILING) tools/oracle/run-css-style-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) $(CSS_STYLE_ORACLE_CEILING) tools/oracle/run-css-style-oracle.sh --controls

check-css-sheet-oracle: ## Compare style sheets, selectors and shadow trees against Chromium, Firefox and the Servo selectors crate, and show the gate fails when it should
# tools/oracle/run-css-sheet-oracle.sh (its header says what is compared; tools/oracle/css_sheet_diff.py says what a divergence is, tools/oracle/css_sheet_divergences.txt lists
# the ones that are not this library's). Documents with `<style>` elements (nested rules, layers, `@scope`, conditional groups) and shadow trees are asked the computed style
# of every element and `querySelectorAll()` of generated selectors, of this library, of Chromium and of Firefox (one pinned image, no network), and the selectors of the Servo
# `selectors` crate (tools/oracle/containers/css/selectors-driver, built with `cargo build --release --locked` and named by CSS_SHEET_ORACLE_SERVO). It is not one of the gates of
# `make test`: it needs a container engine.
check-css-sheet-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-sheet-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-sheet-oracle.sh --controls

check-css-cond-oracle: ## Compare matchMedia and CSS.supports against Chromium and Firefox, and show the gate fails when it should
# tools/oracle/run-css-cond-oracle.sh (its header says what is compared; tools/oracle/css_cond_diff.py says what a divergence is, tools/oracle/css_cond_divergences.txt lists the
# ones that are not this library's). Generated media query lists, supports conditions and declarations are asked in several viewports of this library, Chromium and Firefox (one
# pinned image, no network). It is not one of the gates of `make test`: it needs a container engine.
check-css-cond-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cond-oracle.sh --kind cond && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cond-oracle.sh --kind cond --controls

check-css-rule-oracle: ## Compare insertRule() of at-rules against Chromium and Firefox, and show the gate fails when it should
# The same tool (--kind rule): generated at-rules are inserted into an empty style sheet; what is compared is whether the rule is accepted, its prelude and the descriptors it kept.
check-css-rule-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cond-oracle.sh --kind rule && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cond-oracle.sh --kind rule --controls

check-css-ruleops-oracle: ## Compare insertRule, deleteRule and the keyframes calls against Chromium and Firefox, and show the gate fails when it should
# tools/oracle/run-css-ruleops-oracle.sh (tools/oracle/css_ruleops_diff.py says what is compared and what a divergence is; tools/oracle/css_ruleops_divergences.txt lists the ones that
# are not this library's). Generated sequences of insertions, deletions and keyframes calls on a sheet and the rules in it, and the pairs of adjacent conditions of every list of the
# order of checks, are run by this library, Chromium and Firefox (one pinned image, no network): the exception each call throws, and the text of the rules that are left. It is
# not one of the gates of `make test`: it needs a container engine.
check-css-ruleops-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-ruleops-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-ruleops-oracle.sh --controls

check-css-cssom-oracle: ## Compare mutation sequences of sheets, rules, declarations, media lists, adopted sheets and matchMedia against Chromium and Firefox, and show the gate fails when it should
# tools/oracle/run-css-cssom-oracle.sh (tools/oracle/css_cssom_diff.py says what is compared and what a divergence is; tools/oracle/css_cssom_divergences.txt lists the ones that are not this
# library's). Generated sequences of the CSSOM's operations (insertRule and deleteRule, the selectorText, keyText, name and attribute setters, a declaration's setProperty, removeProperty and
# cssText, a rule's cssText, mediaText and appendMedium, the font feature value maps, replaceSync, adoptedStyleSheets, matchMedia), the pairs of adjacent conditions of every list of the order of
# checks, the page properties of Paged Media Appendix A and the nested-rule runs and preserved kinds are run by this library, Chromium and Firefox (one pinned image, no network):
# the result of each call, and the text of the rules, the media and the disabled flag of each sheet that is left. --controls makes the gate fail on purpose, planted library defects
# (tools/oracle/CSS_CSSOM_ORACLE_PLANTS) included. It is not one of the gates of `make test`: it needs a container engine.
check-css-cssom-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cssom-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-css-cssom-oracle.sh --controls

check-css-property-oracle: ## Compare the CSS property layer against Chromium and Firefox, and show the gate fails when it should
# tools/oracle/run-css-property-oracle.sh (its header says what is compared; tools/oracle/css_prop_diff.py says what a divergence is and
# what explains it). Chromium 156 and Firefox 158 (Gecko, whose style engine is Stylo) are two engines that share no code; they are driven
# through WebDriver BiDi by one driver in one pinned image (tools/oracle/containers/cssprop, pinned by digest in containers/IMAGES), with the
# network off. Every item of a seeded population is asked of this library and of both: `style.setProperty` then `getPropertyValue`, and
# `CSS.supports`. The default population is the core (the controls, the probe `initial` and the witness of every property, and the witnesses of
# the list); a hunt is CSS_PROP_ORACLE_SCOPE=full with CSS_PROP_ORACLE_COUNT=100000 or more, in chunks (CSS_PROP_ORACLE_CHUNK=K/T). Every
# divergence is a line of tools/oracle/css_prop_divergences.txt with a class and a reason, and a witness (css_prop_witnesses.txt) asked again on
# every run; the run fails on an unlisted divergence, one that is gone, one whose count has changed, a witness or a control that does not hold,
# and more entries of class `ours` than the ceiling (CSS_PROP_ORACLE_MAX_OURS, which only goes down and ends at 0).
# **It is then made to fail** (`--controls`): this library's answers and an engine's changed, a control misclassified, the list and the witnesses
# tampered with, and the library built with one rule undone (tools/oracle/CSS_PROPERTY_ORACLE_PLANTS). Outside TEST_GATES: it needs the
# image and a container engine, which `make test` does not.
CSS_PROP_ORACLE_CEILING := CSS_PROP_ORACLE_MAX_OURS=0

check-css-property-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(CSS_DATA_DIR)/wpt/css/support,tools/css/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) $(CSS_PROP_ORACLE_CEILING) tools/oracle/run-css-property-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) $(CSS_PROP_ORACLE_CEILING) tools/oracle/run-css-property-oracle.sh --controls

check-html-serialize-oracle: ## Compare the HTML serializer against html5lib's and parse5's, and show the gate fails when it should
# The same pinned image as check-html-oracle (containers/html: html5lib 1.1 and parse5 8.0.1). The one gate,
#
#   tools/oracle/html_serialize_diff.py   one tree, three serializers: html5lib's, parse5's and src/html/html_serialize.c,
#                                         at the standard's settings, over the trees of the tree-construction vectors and of
#                                         generated and mutated documents (parsed by this library) and over trees no parser
#                                         makes; every divergence is explained by features of the tree, verified by taking
#                                         them out, and is a line of tools/oracle/html_serialize_divergences.txt.
#
# **It is then made to fail.** `run-html-serialize-oracle.sh --controls` corrupts the gate's answers and the list, breaks a
# witness, and compiles the serializer with one rule undone 24 times (tools/oracle/HTML_SERIALIZE_ORACLE_PLANTS), and requires
# exit 3 with a heading each time. `--control NAME` runs one. HTML_SERIALIZE_ORACLE_COUNT and HTML_SERIALIZE_ORACLE_SEED size and
# seed the generated part (a hunt). Outside TEST_GATES, like every gate here that consults an oracle.
check-html-serialize-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(HTML_DATA_DIR)/wpt/html/syntax/parsing/resources,tools/html/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-serialize-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-serialize-oracle.sh --controls

check-html-sniff-oracle: ## Compare the HTML encoding sniffing against html5lib's and a second reading of the standard, and show the gate fails when it should
# The same pinned image as check-html-oracle (containers/html: html5lib 1.1). The one gate,
#
#   tools/oracle/html_sniff_diff.py   generated documents (byte order marks, XML declarations, `<meta>` in every spelling, the edge of
#                                     the 1024 bytes, transport labels certain and tentative, defaults) put to gtext_html_sniff_encoding(),
#                                     to the whole parser and to the incremental one, and to html5lib's input stream (`useChardet` off).
#                                     html_sniff_model.py is a second reading of the standard, written from its text: with html5lib's
#                                     departures switched off it must answer as this library does on every document, and with the smallest
#                                     set of them on, as html5lib did; the switches are the lines of tools/oracle/html_sniff_divergences.txt,
#                                     each with a witness and a control. A disagreement no set explains, a label table that differs, an
#                                     incremental answer that differs from the whole one fail the run.
#
# **It is then made to fail.** `run-html-sniff-oracle.sh --controls` corrupts the gate's answers and the list, breaks a witness, and compiles
# the sniffer (and the decision in html_api.c) with one rule undone 22 times (tools/oracle/HTML_SNIFF_ORACLE_PLANTS), and requires exit 3 with
# a heading each time. `--control NAME` runs one. HTML_SNIFF_ORACLE_COUNT and HTML_SNIFF_ORACLE_SEED size and seed the population (a hunt: the
# list describes the default, 6,000 and seed 1; a chunk of 25,000 takes about a minute). Outside TEST_GATES, like every gate here that
# consults an oracle.
check-html-sniff-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-sniff-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-sniff-oracle.sh --controls

check-html-pipeline-oracle: ## Compare the whole HTML pipeline (bytes in, tree and serialization out) against html5lib and parse5, and show the gate fails when it should
# The same pinned image as check-html-oracle (containers/html: html5lib 1.1 and parse5 8.0.1). The one gate,
#   tools/oracle/html_pipeline_diff.py   bytes in the encodings of the Encoding Standard (with and without a byte order mark, a `<meta>`, a transport
#                                        label certain or tentative, a default) and fragments in random contexts, through the public API: the encoding
#                                        decision against html5lib's, the reading of the bytes against html5lib's codec (and the standard's model), the
#                                        tree for the bytes and for their text against both, the serializer against each reference's own, the serialization
#                                        read again by this library and both references, and the verdict "the second tree equals the first" against parse5's.
#                                        Every divergence of a tree is reduced to a minimal reproducer and named by what that holds; the classes are
#                                        the lines of tools/oracle/html_pipeline_divergences.txt. About 6,000 items, a minute and a half.
# **It is then made to fail.** `run-html-pipeline-oracle.sh --controls` corrupts the gate's answers and the list (eight ways), and compiles this library
# with one rule undone in each layer (tools/oracle/HTML_PIPELINE_ORACLE_PLANTS: sniffing, the Encoding module, the tokenizer, the tree builder, the
# serializer) and requires exit 3 each time; about twenty minutes. HTML_PIPELINE_ORACLE_COUNT sizes a hunt (see tools/oracle/run-html-pipeline-oracle.sh).
check-html-pipeline-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,third_party/html/wpt/html/syntax/parsing/resources,tools/html/fetch.sh); \
	$(call REQUIRE_DATA,third_party/encoding,tools/encoding/fetch.sh); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-pipeline-oracle.sh && \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-html-pipeline-oracle.sh --controls

check-html-sanitizer-oracle: $(APP_DIR)/$(STATIC_TARGET) ## Interpret sanitizer outputs with the pinned Chromium browser
	@set -e; \
	runner="$(BUILD_DIR)/sanitize-html-ours"; \
	$(CC) $(CFLAGS) $(INCLUDE) -o "$$runner" tools/oracle/sanitize_html_ours.c \
		$(TEXTLIBRARY) $(LDFLAGS) -Wl,-rpath,"$(PREFIX)/lib/ghoti.io"; \
	SANITIZE_OURS="$$runner" $(ORACLE_RUN) chromium -- python3 tools/oracle/sanitizer_chromium.py

check-ini-git-oracle: ## Compare the git config reader against git itself
# git config has **one** reference, unlike Desktop Entry's two, and that is the
# weakness this gate is built around rather than a convenience: the same program
# decides whether a file is legal and what its values are, so a clean run cannot
# tell "we agree" from "we are both wrong the same way". What stands in for the
# second reference is the generator's own intent - every rule written down from
# git-config(1) and from measurement before either program is asked - so a rule
# both got wrong fails `intent` while passing `legality`.
#
# There is also no corpus to fall back on, and that is measured rather than
# asserted. Over the 25 git config files on this machine - every `.git/config`
# under $HOME plus /etc/gitconfig - 24 carry a quoted subsection and **zero** carry
# any of: a dotted subsection, a continuation, a quoted value, a valueless key, an
# inline comment, a repeated key, a `;` comment line, CRLF, a preamble entry, or a
# non-ASCII byte. A conformance run over them would score one construct out of
# eleven and print clean, which is the shape this repository keeps meeting.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
check-ini-git-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-git-oracle.sh

check-ini-editorconfig-oracle: ## Compare the EditorConfig reader against both cores
# **Two references that disagree, and neither is an authority** - which is a third
# situation, distinct from both of the gates around it. Desktop Entry has two
# references that disagree and between them decide the answers; git config has one
# that decides everything; EditorConfig has two that disagree *and a normative
# conformance suite that both of them fail*.
#
# So the specification gets the vote. `intent` scores our verdict against
# specification 0.17.2 as tools/oracle/ini_ec_gen.py writes it down; `values-c` and
# `values-py` score only over documents carrying no construct that core is known to
# get wrong; and `divergence-c` and `divergence-py` assert that each known
# departure **is still there**, per axis. That last score is the unusual one and it
# is the point: a core fixed upstream fails it loudly rather than silently
# inflating the values score, and a generator that stopped emitting the
# discriminating document fails it too.
#
# Their agreement is also worth less than the Desktop Entry pin's, because the
# sharing is structural rather than incidental: both cores descend from Python's
# `ConfigParser`, and the one rule they agree on while contradicting the
# specification - a value truncated at a whitespace-preceded `#` or `;` - is
# exactly the inherited behaviour. containers/IMAGES says so where the pin is.
#
# The differential deliberately needs **no glob matcher**: every section name the
# generator emits is a literal filename and the query is one of those names. A
# filepath glob is the subject of 130 of the suite's 202 assertions and is not a
# text library's job, so the glob-bearing documents are conformance-ini-editorconfig's.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
check-ini-editorconfig-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-editorconfig-oracle.sh

check-ini-systemd-oracle: ## Compare the systemd reader against systemd itself
# **The instrument answers a different question than it appears to**, and finding that
# out was most of the work: `systemd-analyze verify` **exits 0 on a syntax error**. It
# warns, skips the offending line, and keeps the file; the exit status reports semantic
# failure, such as a service with no ExecStart=. A gate built on it would have scored
# every syntactically broken document as legal and printed clean.
#
# So the gate reads the **diagnostics** and classifies them into line-grammar faults
# and everything else, and values come back through `Environment=` - the one setting
# that echoes each parsed word verbatim, after unquoting, unescaping and word
# splitting. Two limits of that channel are measured and live in the denominator: it
# rewrites a CR to an LF and truncates a message at 2,097 bytes.
#
# systemd and this module **disagree on purpose**: systemd keeps a file with a bad line
# and drops the line, while this refuses the document. So `grammar` compares the
# *presence* of a fault rather than the recovery. And one score asserts that systemd is
# **still wrong** about a byte-order mark before anything but a section header, which it
# skips too late - a reference fixed upstream fails that loudly rather than quietly
# inflating the others.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
check-ini-systemd-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-systemd-oracle.sh

check-ini-configparser-oracle: ## Compare the configparser reader against CPython's
# **One reference, and it is also the specification** - the weakest position any dialect
# in this module is in. git config has a lone reference too, but `git-config(1)` exists
# to disagree with git; the Python documentation describes what `configparser` does and
# says so. So two things carry the weight instead: the generator's own reading, scored as
# `intent`, and conformance-ini-configparser's 703 real files, 224 of which the reference
# refuses.
#
# The reference reads a **file**. Python's universal-newline translation applies to
# `read(path)` and not to `read_string()`, and of 38 documents probed both ways a lone CR
# is the only thing they disagree about. A file is what an INI document is.
#
# Three axes are excluded from `values` and asserted separately: `configparser` works on
# Python `str`, so its whitespace and its case folding are Unicode's, and a byte-oriented
# reader cannot ask either question of one byte. The `divergence` score is that each
# departure is **still there** - a change to the fold fails loudly rather than quietly
# inflating `values`.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
check-ini-configparser-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-configparser-oracle.sh

conformance-ini-win32: ## Score the Win32 reader over this machine's .ini files
# **Real bytes of the right shape from the wrong provenance**, and the gate prints
# that with every run. This machine has two `.ini` files a Windows application
# wrote, both inside a wine prefix; what it has hundreds of are freedesktop and
# Python `.ini` and `.cfg` files. The profile API reads any of them, so they are a
# valid population for "do we agree with the reference about real bytes" and no
# population at all for "is this format used this way".
#
# Worth having anyway, and the reason is configparser's: of that dialect's three
# defects the **corpus** found the cheapest one - a value beginning with `;`,
# present in 331 of 479 real files and in none of the 102 probes or 88 generator
# axes. This is the same instrument aimed at a weaker population.
#
# The comparison is the differential's own, with `--corpus` instead of generated
# documents: one implementation, two populations.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
conformance-ini-win32: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/conformance/run-ini-win32.sh

check-ini-win32-oracle: ## Compare the Win32 reader against wine's profile API
# **The reference is wine, not Windows**, and the gate prints that with every run.
# Two of this dialect's thirty rules have a second, independent source - Microsoft's
# documentation for `GetPrivateProfileString` states quote stripping and case
# insensitivity - and the other twenty-eight rest on one reimplementation. That is a
# weaker position than any other INI dialect here is in, configparser included: there
# the reference is at least the artifact everyone else reads.
#
# What offsets it is that the reference has **three entry points and two of them
# disagree about the most consequential rule in the format**.
# `GetPrivateProfileString` retrieves `;disabled=1`; `GetPrivateProfileSection` does
# not list it. So this is a two-reference differential built from one implementation,
# scored both ways, with the disagreement asserted by the `divergence` score rather
# than resolved by picking a side quietly. The dialect follows the enumeration API.
#
# **There is no REFUSES table, because this dialect refuses nothing.** The key charset
# is open, the empty key and empty section name are both spellable, a line with no
# separator is a valueless entry, and an unclosed header is an ordinary line. `intent`
# checks exactly that: a byte sequence this reader will not parse is a defect, and no
# reference can report one.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
check-ini-win32-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-win32-oracle.sh

check-ini-win32-encoding-oracle: ## Compare the UTF-16 decode against the profile API
# **A UTF-16 `.ini` is a question the reference answers**, which is why this gate
# exists and why the UTF-16 decode is not simply asserted in a header. Given the same
# document as UTF-8 and as UTF-16LE-with-a-mark, `GetPrivateProfileSectionNames` and
# `GetPrivateProfileString` return the same sections and the same values - so every
# generated document can be asked in three encodings and scored on all three.
#
# **Without a mark the reference reads nothing**: no sections, every lookup MISSING,
# because the first line reads as a section name beginning with a NUL and the API
# hands back C strings. That is the corroboration for having no content heuristic,
# and it is a better reason than the one it replaces: not "this machine has no
# BOM-less UTF-16 file to calibrate a guess against" but "the reference does not
# guess, and a reader that did would be reading a document it does not read".
#
# Not in `conformance-all` and not in `make test`, for the reason every gate needing
# the pinned image is not: it needs that image. Its ASCII-only population is stated
# with the number - the A entry points transcode to the host code page, so a non-ASCII
# document is the channel narrowing rather than a disagreement, and those are counted
# out loud rather than dropped.
check-ini-win32-encoding-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) \
		tools/oracle/run-ini-win32-encoding-oracle.sh

check-ini-win32-authored-oracle: ## Score against files the profile API itself wrote
# **The population whose provenance is right by construction**, and the only answer
# this host can give to what `conformance-ini-win32` states about itself: that its 701
# files are real bytes of the right shape from the wrong provenance. Two `.ini` files
# here were written by a Windows application. Nothing can change that; what can be
# changed is who writes the population, and `WritePrivateProfileString` is the other
# half of the same reference.
#
# It is also the only gate that exercises the reference as a **writer**; every other
# ask here is about what a lookup returns. What it confirmed on its first run was
# already measured by a one-off probe and already written down - the authoring call
# strips a value's leading and trailing whitespace, so `"  padded  "` reaches the file
# as `padded`. The gain is that the rule is now under a gate rather than in a
# sentence.
#
# Not in `conformance-all`, for the same reason as the other two: it needs the pinned
# image.
check-ini-win32-authored-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) \
		tools/oracle/run-ini-win32-authored-oracle.sh

check-ini-oracle: ## Compare the Desktop Entry reader against both of its references
# The gate the corpus cannot be. Every `.desktop` file on this machine is already
# valid, so conformance-ini-desktop-entry scores acceptance and preservation and
# reaches no refusal at all: no real file here carries a duplicate key, a `;`
# comment, a BOM, CRLF or a non-ASCII name. This generates them.
#
# Two references, in one image, over the same bytes in one pass, because they
# answer different halves of one question and disagree about the answer: GKeyFile
# says what a value *is* and accepts documents section 3.2 forbids;
# desktop-file-validate says whether a document is *legal* and refuses them. A
# differential against either alone would agree with that one's blind spot.
#
# Four scores with four denominators, plus the generator's own intent as a third
# reading, plus a zero-axis check: an axis the generator stopped emitting fails
# the gate rather than quietly shrinking the population.
#
# Outside TEST_GATES, like every gate here that consults an oracle.
# Needs the built-here image: make oracle-images.
check-ini-oracle: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(ORACLE_ENV) $(CONFORMANCE_ENV) tools/oracle/run-ini-oracle.sh

check-metaschema: ## Fail if the embedded meta-schemas are not what json-schema.org publishes
# The nineteen documents under $(METASCHEMA_SRC) - 2020-12's nine, 2019-09's
# seven, and one each for draft-07, draft-06 and draft-04 - are somebody else's,
# embedded so that a schema which validates another schema needs no resolver
# and no socket. That makes this file the one place in the repository where a
# silent edit would change what "a valid schema" means in any of those
# dialects, with nothing to compare against. Regenerating from the published
# documents and diffing is the comparison; it is also a content check, since
# the bytes are verbatim and any difference at all is a difference from what is
# published.
	@$(REQUIRE_PYTHON3); \
	$(call REQUIRE_DATA,$(METASCHEMA_DIR),tools/metaschema/fetch.sh); \
	tmp=$$(mktemp -d) || exit 1; \
	trap 'rm -rf "$$tmp"' EXIT; \
	if ! python3 tools/metaschema/gen_metaschema.py --out "$$tmp" >/dev/null 2>"$$tmp/err"; then \
		printf "\033[0;31m\n### The meta-schema generator failed ###\033[0m\n" >&2; \
		cat "$$tmp/err" >&2; \
		exit 1; \
	fi; \
	if ! diff -u $(METASCHEMA_SRC)/metaschema_docs.c "$$tmp/metaschema_docs.c" >"$$tmp/diff" 2>&1; then \
		printf "\033[0;31m\n### The embedded meta-schemas are not what is published ###\033[0m\n" >&2; \
		head -40 "$$tmp/diff" >&2; \
		printf "\nEither the committed file was edited, or the fetched documents are\n" >&2; \
		printf "not the published ones. Refetch and regenerate with:\n" >&2; \
		printf "  tools/metaschema/fetch.sh && tools/metaschema/gen_metaschema.py\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mEmbedded meta-schemas are byte-identical to what json-schema.org publishes.\033[0m\n"

conformance-json-schema: ## Score the schema engine against JSON-Schema-Test-Suite (clones it on first use)
conformance-json-schema: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-json-schema.sh

# Every draft this engine reads, each at its own floor.
#
# The target above scores one directory - 2020-12 unless JSS_DRAFT says
# otherwise - so until this existed the three older drafts were measured by
# hand and nothing failed when one of them lost an assertion. That was not
# hypothetical: draft-07 and draft-06 each sat eight assertions short of the
# other two for as long as there was no target that would have said so, and the
# defects behind them were things only those two directories ask about.
#
# One `make` per draft rather than a loop, so that a failure names the draft in
# the line that fails.
JSS_DRAFTS := draft2020-12 draft2019-09 draft7 draft6 draft4

conformance-json-schema-all: ## Score the schema engine against every draft it reads
conformance-json-schema-all: $(CONFORMANCE_LIB)
	@fail=0; \
	for draft in $(JSS_DRAFTS); do \
		printf "\033[0;36m### JSON-Schema-Test-Suite: $$draft ###\033[0m\n"; \
		JSS_DRAFT=$$draft $(CONFORMANCE_ENV) \
			tools/conformance/run-json-schema.sh || fail=1; \
	done; \
	if [ $$fail -ne 0 ]; then \
		printf "\033[0;31m\n### A draft did not meet its floor ###\033[0m\n" >&2; \
		exit 1; \
	fi; \
	printf "\033[0;32mEvery draft met its floor.\033[0m\n"

conformance-json-to-toml: ## Score gtext_json_to_toml() over JSONTestSuite's documents
conformance-json-to-toml: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-json-to-toml.sh

conformance-ini-desktop-entry: ## Score the INI reader over this machine's Desktop Entry files
# The one conformance target whose corpus is neither fetched nor pinned, because
# no Desktop Entry test suite exists to fetch. What exists is a large population
# of real files on any Linux system, so the denominator is derived at run time
# and printed, and an empty corpus fails rather than scoring 0 of 0.
#
# It scores acceptance and preservation - parse, byte-identical rewrite, and the
# generic dialect's inherited parity - and not refusal, because every file in the
# corpus is already valid. The refusals are in tests/test-ini.cpp.
conformance-ini-desktop-entry: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-ini-desktop-entry.sh

conformance-ini-editorconfig: ## Score the INI reader against editorconfig-core-test
# The only INI target whose number is a **pass count against a normative suite**
# rather than an agreement with a reference: EditorConfig 0.17.2 says a conforming
# core "must pass the tests in the core-tests repository", so the floor is all of
# them and the suite commit is pinned in tools/conformance/EDITORCONFIG_SUITE_COMMIT.
#
# 34 of the suite's 202 assertions test the grammar. The other 168 test a filepath
# glob matcher (130), file discovery (24), value semantics (10) and a command line
# (3), none of which is a text library's job - quoting 202 and scoring a sixth of
# it would be the wrong number.
#
# **Both reference cores score 33 of these 34**, so this target is the one place
# in the module where agreeing with the reference implementations everywhere would
# be a failure. They are used as differential oracles instead, by
# check-ini-editorconfig-oracle.
#
# The script runs a **control** first - the harness's own glob matcher and section
# merge against a throwaway Python parser - which must score 34 of 34 before the
# library is asked anything, because the harness has to resolve properties itself
# and a harness that has never been shown to work cannot fail for the right reason.
conformance-ini-editorconfig: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-ini-editorconfig.sh

conformance-ini-systemd: ## Score the INI reader over this machine's systemd units
# Acceptance and preservation only, because **this machine has no systemd**: the unit
# files are shipped by other packages, PID 1 is `init`, and there is no
# `systemd-analyze` here to say whether one is valid. The Desktop Entry corpus comes
# with a validator and this one does not.
#
# The gate prints **which constructs the corpus does not contain**, and those zeros are
# the finding rather than a footnote: a `;` comment, CRLF, a BOM and every escape appear
# in no unit file on this machine, so a clean run says nothing about them.
# check-ini-systemd-oracle is what does.
conformance-ini-systemd: $(CONFORMANCE_LIB)
	@$(CONFORMANCE_ENV) tools/conformance/run-ini-systemd.sh

conformance-ini-configparser: ## Score the INI reader against configparser over this machine's .cfg and .ini files
# **The only INI corpus gate whose reference is installed**, and that changes what a
# corpus can be asked. `configparser` is in the standard library of the python3 that
# scores this, so every file gets all three questions - do we accept what it accepts,
# does every value agree, and is the rewrite byte for byte - where the Desktop Entry
# corpus can only be asked legality and the systemd corpus only acceptance.
#
# **A `.cfg` extension does not mean the file is one of these documents**, and the gate
# measures that rather than filtering it away: 224 of the 703 files here are not
# configparser documents at all - most `lit.cfg` files are Python scripts - and they are
# the only **refusals** a real corpus of this format offers. They stay in the
# denominator, because a reader that accepted them would be wrong in the one direction
# no generated document tests.
#
# 78 files are excluded from the values score for a measured reason - `configparser`
# strips Unicode whitespace and this reader strips ASCII whitespace - and the gate
# **asserts that every excluded file really does differ**, so an exclusion cannot widen
# quietly.
conformance-ini-configparser: $(CONFORMANCE_LIB)
	@$(REQUIRE_PYTHON3); \
	$(CONFORMANCE_ENV) tools/conformance/run-ini-configparser.sh

conformance-all: ## Score every parser against its external corpus
# **conformance-ini-win32 is deliberately not here.** Every gate in this list runs
# with what the machine already has - a local corpus, an installed reference, or a
# pinned suite checkout - and none of them needs a container. The Win32 corpus gate
# does: its reference is wine inside the pinned image, by design rather than by
# accident, because pinning the host's wine is not something this library can do.
# Adding it would quietly change this target's contract from "needs this machine" to
# "needs podman", so it sits with the oracle gates instead, where that requirement is
# already the rule. `make conformance-ini-win32` runs it.
conformance-all: conformance conformance-fastpath conformance-json conformance-csv conformance-xml conformance-html-tokenizer conformance-html-tree conformance-html-encoding conformance-html-serializer conformance-css-syntax conformance-json-schema-all conformance-jsonpath conformance-toml conformance-toml-next conformance-json-to-toml conformance-ini-desktop-entry conformance-ini-editorconfig conformance-ini-systemd conformance-ini-configparser

coverage: ## Build instrumented, run the tests, and report line coverage
# Cleans first because the object files would otherwise be reused without the
# instrumentation, then cleans and rebuilds at the end: leaving the
# instrumented objects behind would have a later `make` silently link them,
# and leaving the tree cleaned would break any sibling project that links
# this one. The cost is one extra build; coverage is not run often.
	@$(MAKE) --no-print-directory clean > /dev/null
# The instrumented build, the report, and the restoration of the tree are one
# shell command so that the cleanup runs whatever fails.  Letting a failure
# stop the recipe leaves the --coverage objects in build/, and the next
# ordinary `make` links them into a library that needs the gcov runtime; every
# later build then fails with undefined references to __gcov_init until
# somebody works out why.  That is exactly what the cleanup exists to prevent,
# so it must not itself be skipped by the failure it is there to survive.
#
# TEST_GATES is cleared because --coverage links the gcov runtime, which
# exports mangle_path.  check-symbols is right to reject that in a shipping
# build, but it is not a defect in an instrumented one, and it made this
# target fail before it ever produced a report.
#
# COVERAGE_MIN, when set, makes the report fail below that percentage.  CI
# passes one so that coverage can only be argued upward; a local run without it
# just prints the numbers.
#
# **Re-derive the number before arguing about it.** The floor in CI sat at 73
# while the figure was 83.1%, which is not a coverage problem but a gate that
# could not fail: ten points of regression would have met it. The report prints
# the headroom for that reason, and says when there is too much of it.
	@status=0; \
	$(MAKE) --no-print-directory test TEST_GATES= \
		EXTRA_CFLAGS="--coverage -O0" \
		EXTRA_LDFLAGS="--coverage" > /dev/null || status=$$?; \
	if [ $$status -eq 0 ]; then \
		COVERAGE_MIN=$(COVERAGE_MIN) tools/coverage.sh $(OBJ_DIR) || status=$$?; \
	else \
		printf "coverage: the instrumented test run failed; no report\n" >&2; \
	fi; \
	$(MAKE) --no-print-directory clean > /dev/null; \
	$(MAKE) --no-print-directory all > /dev/null; \
	exit $$status

help: ## Display this help
	@grep -E '^[ a-zA-Z_-]+:.*?## .*$$' Makefile | sort | sed 's/\([^:]*\):.*## \(.*\)/\1:\2/' | awk -F: '{printf "%-15s %s\n", $$1, $$2}' | sed "s/(SUITE)/$(SUITE)/g; s/(PROJECT)/$(PROJECT)/g; s/(BRANCH)/$(BRANCH)/g"


####################################################################
# Flag stamps
####################################################################
# Each build tree carries the flag string it was built with. The stamp is
# rewritten only when that string differs -- written to a scratch file,
# compared, moved into place only on a difference -- so its mtime moves on a
# flag change and on nothing else. The object rules above depend on it.
#
# This replaces listing `Makefile` as a prerequisite, which was too broad (a
# comment-only edit recompiled everything) and too narrow (a command-line
# override such as `make EXTRA_CFLAGS=-O2` changes no file's mtime and so was
# invisible).
#
# These rules sit at the end of the file for two reasons. A rule's target
# expands when make reads the line, so a stamp rule above its own OBJ_DIR
# definition has an empty target: not an error, just a rule that silently does
# not exist. And the first target in a makefile is the default goal, so a stamp
# rule above `all:` makes a bare `make` build the stamp and nothing else.
.PHONY: force-flags

$(FLAGS_STAMP): force-flags
	@mkdir -p $(@D)
	@printf '%s\n' '$(CFLAGS) $(CXXFLAGS) $(LDFLAGS) $(INCLUDE)' > $@.new
	@cmp -s $@.new $@ 2>/dev/null && rm -f $@.new || mv -f $@.new $@

$(ASAN_FLAGS_STAMP): force-flags
	@mkdir -p $(@D)
	@printf '%s\n' '$(ASAN_CFLAGS) $(ASAN_CXXFLAGS) $(ASAN_LDFLAGS) $(INCLUDE)' > $@.new
	@cmp -s $@.new $@ 2>/dev/null && rm -f $@.new || mv -f $@.new $@

$(TSAN_FLAGS_STAMP): force-flags
	@mkdir -p $(@D)
	@printf '%s\n' '$(TSAN_CFLAGS) $(TSAN_CXXFLAGS) $(TSAN_LDFLAGS) $(INCLUDE)' > $@.new
	@cmp -s $@.new $@ 2>/dev/null && rm -f $@.new || mv -f $@.new $@

$(FUZZ_FLAGS_STAMP): force-flags
	@mkdir -p $(@D)
	@printf '%s\n' '$(FUZZ_SAN) $(FUZZ_LIB_FLAGS) $(FUZZ_BIN_FLAGS) $(INCLUDE)' > $@.new
	@cmp -s $@.new $@ 2>/dev/null && rm -f $@.new || mv -f $@.new $@
