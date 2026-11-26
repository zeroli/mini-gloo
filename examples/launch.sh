#!/usr/bin/env bash
# 在本机启动 N 个 mini_gloo_demo 进程（Linux / macOS）。
# 用法：./examples/launch.sh [N] [path/to/mini_gloo_demo]
set -u
SIZE=${1:-4}
EXE=${2:-build/examples/mini_gloo_demo}
STORE=$(mktemp -d /tmp/mini_gloo_rdzv.XXXXXX)
echo "rendezvous directory: $STORE"

pids=()
for ((rank = 0; rank < SIZE; rank++)); do
  "$EXE" --rank "$rank" --size "$SIZE" --store "$STORE" &
  pids+=($!)
done

failed=0
for pid in "${pids[@]}"; do
  wait "$pid" || failed=$((failed + 1))
done
rm -rf "$STORE"
if [ "$failed" -eq 0 ]; then
  echo "all $SIZE ranks succeeded"
else
  echo "$failed rank(s) failed"
  exit 1
fi
