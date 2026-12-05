#!/usr/bin/env bash
# Downloads the compiler this project is built with, Arm GNU Toolchain
# 14.3.rel1 for 64-bit Linux, into toolchain/ at the top of the repository,
# where md9600/Makefile looks for it. Nothing is installed system-wide.
#
#   scripts/fetch-toolchain.sh
#
# On another system, install any arm-none-eabi toolchain yourself and build
# with:  make TOOLCHAIN=<folder holding arm-none-eabi-gcc>
set -euo pipefail

NAME=arm-gnu-toolchain-14.3.rel1-x86_64-arm-none-eabi
URL=https://developer.arm.com/-/media/Files/downloads/gnu/14.3.rel1/binrel/$NAME.tar.xz
SHA256=8f6903f8ceb084d9227b9ef991490413014d991874a1e34074443c2a72b14dbd

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DEST=$ROOT/toolchain
ARCHIVE=$DEST/dl/$NAME.tar.xz

if [ -x "$DEST/$NAME/bin/arm-none-eabi-gcc" ]; then
	echo "Already there: $DEST/$NAME"
	exit 0
fi

if [ "$(uname -s)-$(uname -m)" != "Linux-x86_64" ]; then
	echo "This script fetches the 64-bit Linux toolchain only." >&2
	echo "Get one for your system from https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads" >&2
	echo "and build with: make TOOLCHAIN=<folder holding arm-none-eabi-gcc>" >&2
	exit 1
fi

mkdir -p "$DEST/dl"
if [ ! -f "$ARCHIVE" ]; then
	echo "Downloading $NAME.tar.xz (150 MB)"
	curl -L --fail --progress-bar -o "$ARCHIVE.part" "$URL"
	mv "$ARCHIVE.part" "$ARCHIVE"
fi

echo "Checking the download"
echo "$SHA256  $ARCHIVE" | sha256sum --check --quiet

echo "Unpacking (1.2 GB)"
tar -xJf "$ARCHIVE" -C "$DEST"

"$DEST/$NAME/bin/arm-none-eabi-gcc" --version | head -n 1
echo "Done. Build with: cd md9600 && make HW=5"
