# Makefile                                                       -*-makefile-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

MAKEFLAGS += --no-builtin-rules
.SUFFIXES:

# The compiler that builds the plugin (etc/$(TOOLCHAIN)-toolchain.cmake), and
# the clang-tidy that loads it. clang-tidy's major must be the LLVM the
# plugin is built against; configure checks.
TOOLCHAIN ?= gcc-16
CLANG_TIDY ?= clang-tidy-23
CONFIG ?= RelWithDebInfo

UV := $(shell command -v uv 2> /dev/null)
CMAKE ?= $(UV) run cmake
CTEST ?= $(UV) run ctest
PRE_COMMIT ?= $(UV) run pre-commit

BUILD_DIR ?= .build/build-$(TOOLCHAIN)

CLANG_TIDY_PATH := $(shell command -v $(CLANG_TIDY) 2> /dev/null)

.PHONY: default
default: test

$(BUILD_DIR)/CMakeCache.txt:
	$(CMAKE) -S . -B $(BUILD_DIR) -G Ninja \
	-DCMAKE_BUILD_TYPE=$(CONFIG) \
	-DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
	-DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/etc/$(TOOLCHAIN)-toolchain.cmake \
	$(if $(CLANG_TIDY_PATH),-DALGORITHMS_CHECK_CLANG_TIDY=$(CLANG_TIDY_PATH)) \
	$(CMAKE_ARGS)

.PHONY: configure
configure: $(BUILD_DIR)/CMakeCache.txt ## Configure the build

.PHONY: compile
compile: $(BUILD_DIR)/CMakeCache.txt ## Build the plugin
	$(CMAKE) --build $(BUILD_DIR)

.PHONY: style
style: $(BUILD_DIR)/CMakeCache.txt ## Run the checks over the plugin's own sources
	$(CMAKE) --build $(BUILD_DIR) --target style

.PHONY: test
test: compile style ## Build the plugin, check its sources, and run the tests
	$(CTEST) --test-dir $(BUILD_DIR) --output-on-failure

.PHONY: lint
lint: ## Run every pre-commit hook over the tree
	$(PRE_COMMIT) run -a

.PHONY: clean
clean: ## Delete the build tree
	rm -rf $(BUILD_DIR)

.PHONY: help
help: ## Show this help
	@grep -E '^[a-z-]+:.*## ' $(MAKEFILE_LIST) | awk -F ':.*## ' '{printf "%-12s %s\n", $$1, $$2}'
