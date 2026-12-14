#!/bin/sh
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
# Build a QNX 8 x86_64 QEMU image and boot it headless.
# Requires a sourced qnxsdp-env.sh. Does not download or vendor the SDP.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
STAGE="$ROOT/build/qnx-stage"
IMG="${INFUSAFE_IMAGE_DIR:-$HOME/infusafe-qnx-image}"

if ! command -v mkqnximage >/dev/null 2>&1; then
    echo "mkqnximage is not on PATH. Source qnxsdp-env.sh from QNX SDP 8.0 first." >&2
    exit 1
fi
if [ -z "${QNX_HOST:-}" ]; then
    echo "QNX_HOST is unset. Source qnxsdp-env.sh before running this script." >&2
    exit 1
fi

make -C "$ROOT"

mkdir -p "$STAGE" "$IMG/local/snippets"
for b in pumpd dersd safetyd alarmd faultctl logverify hog pumpctl; do
    cp "$ROOT/build/$b" "$STAGE/$b"
done
cp "$ROOT/data/drug_library.jsonl" "$STAGE/drug_library.jsonl"
cp "$ROOT/qnx/image/snippets/"* "$IMG/local/snippets/"

cd "$IMG"
# --extra-dirs is searched for snippets. Copying into local/snippets is
# what actually attaches them to this image project. Both are done.
exec mkqnximage \
    --type=qemu \
    --arch=x86_64 \
    --extra-dirs="$ROOT/qnx/image" \
    --repos="$STAGE" \
    --run=-h \
    "$@"
