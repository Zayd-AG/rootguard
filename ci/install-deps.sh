#!/usr/bin/env bash
# Packages for building and testing RootGuard on Ubuntu 24.04 (the GitHub runner image).
# Used by .github/workflows/ci.yml; also runnable in an ubuntu:24.04 container to check CI
# locally. Frama-C is not installed here: `make prove` runs it from its Docker image.
set -euo pipefail
SUDO=$([ "$(id -u)" -eq 0 ] && echo "" || echo sudo)
$SUDO apt-get update -q
$SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
  make gcc gcc-riscv64-unknown-elf libc6-dev \
  qemu-system-misc \
  python3 python3-cryptography python3-pytest \
  clang libclang-rt-18-dev
