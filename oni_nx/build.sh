#!/bin/sh
# Build oni_nx.nsp in the AArch32 toolchain container (runtime/tools/docker_build.sh).
# First, once: build libnx32 (../libnx32/build.sh) and mesa32 (../mesa32/build.sh).
#   ./build.sh            oni_nx.nsp + oni_nx.build
#   ./build.sh clean
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
if [ -z "${DCR_LIBNX32:-}" ] && [ -f "$HERE/../libnx32/prefix/lib/libnx.a" ]; then
  DCR_LIBNX32="$HERE/../libnx32/prefix"
  export DCR_LIBNX32
fi
# the engine library is built outside this folder (oni-armhf/Makefile.switch);
# the toolchain container only mounts this folder, so bring the lib inside
mkdir -p "$HERE/lib"
cp -f "$HERE/../oni-armhf/build-switch/liboniengine.a" "$HERE/lib/"
exec "$HERE/runtime/tools/docker_build.sh" "$@"
