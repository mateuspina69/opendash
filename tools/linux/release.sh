#!/usr/bin/env bash
# The Linux release folder: opendash built in tools/linux/Dockerfile's container, checked to need nothing but glibc
# (GLIBC_MAX at most) and the Vulkan loader.
#   tools/linux/release.sh <work folder> [jobs]   -> <work folder>/OpenDash
set -euo pipefail
GLIBC_MAX=2.31
src=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"
work=$(cd "$1" && pwd)
jobs=${2:-$(nproc)}

python3 "$src/tools/fetch_sdks.py" --only fidelityfx-vk
docker build -t opendash-linux-build "$src/tools/linux"
docker run --rm --user "$(id -u):$(id -g)" --cpus "$jobs" -v "$src:$src" -v "$work:$work" opendash-linux-build bash -euc "
    cmake -S '$src' -B '$work/build' -G Ninja -DCMAKE_BUILD_TYPE=Release -DOD_PORTABLE=ON -DOD_BUILD_TESTS=OFF
    cmake --build '$work/build' --target opendash -j $jobs
    rm -rf '$work/OpenDash'
    cmake --install '$work/build' --prefix '$work/OpenDash' --strip
"

exe=$work/OpenDash/opendash
extra=$(objdump -p "$exe" | awk '$1 == "NEEDED" {print $2}' |
        grep -vE '^(lib(c|m|dl|rt|pthread)\.so\.[0-9]+|ld-linux-x86-64\.so\.2|libvulkan\.so\.1)$' || true)
[ -z "$extra" ] || { echo "the exe needs libraries a system may not have:" $extra >&2; exit 1; }
glibc=$(objdump -T "$exe" | grep -oE 'GLIBC_[0-9.]+' | cut -d_ -f2 | sort -uV | tail -1)
[ "$(printf '%s\n' "$glibc" "$GLIBC_MAX" | sort -V | tail -1)" = "$GLIBC_MAX" ] ||
    { echo "the exe needs glibc $glibc (at most $GLIBC_MAX)" >&2; exit 1; }
echo "$work/OpenDash: glibc $glibc, only the Vulkan loader besides"
