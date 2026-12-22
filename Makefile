# Cardboard Engine - build entry point.
# Copyright (C) 2026 Cardboard Engine contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Manual make builds are retired. Every former build target below prints a
# notice pointing at CEBS (Cardboard Engine Build System) instead of building
# anything. Use ./cebs directly, or `make cebs` / `make cebs-test` /
# `make cebs-doctor`, which still forward to it. See docs/cebs.md.
#
# The PS5 cross-build lives in Makefile.ps5 and is run directly with
# `make -f Makefile.ps5 PS5_OPENGL_PREFIX=...` (see docs/ps5.md).

SHELL := /bin/sh
CEBS_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

.DEFAULT_GOAL := all

.PHONY: all run clouds water sdf-terrain raytrace arcade arcade-capture \
	editor editor-capture test capture clean ps5 ps5-elf ps5-syntax \
	ps5-deploy image-diff shaders script help cebs cebs-test cebs-doctor

# Former build commands: print the deprecation notice.
all run clouds water sdf-terrain raytrace arcade arcade-capture \
editor editor-capture test capture clean ps5 ps5-elf ps5-syntax \
ps5-deploy image-diff shaders script help:
	@sh "$(CEBS_DIR)tools/cebs/make-notice.sh"

# CEBS passthroughs.
cebs:
	@"$(CEBS_DIR)cebs"

cebs-test:
	@"$(CEBS_DIR)cebs" test

cebs-doctor:
	@"$(CEBS_DIR)cebs" doctor
