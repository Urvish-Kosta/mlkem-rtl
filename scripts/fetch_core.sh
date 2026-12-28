#!/usr/bin/env bash
# Fetch the RISC-V core at a fixed commit, so results stay reproducible.
set -euo pipefail
dir="$1"
commit=ad58ab9175ae5f2d937d5e45d0e088adb57abdd7
if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" != "$commit" ] || [ ! -f "$dir/rtl/core/core_pipe.sv" ]; then
  rm -rf "$dir"
  git clone -q https://github.com/Urvish-Kosta/riscv-rv32im-core "$dir"
  git -C "$dir" -c advice.detachedHead=false checkout -q "$commit"
fi
