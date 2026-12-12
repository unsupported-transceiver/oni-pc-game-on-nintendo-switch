#!/usr/bin/env bash
# =============================================================================
# build/docker-build.sh - run the Oni armhf build inside the PortMaster builder
# =============================================================================
#
# The PortMaster builder image is aarch64. We build a 32-bit ARM (armhf) binary
# so void* stays 4 bytes. This wrapper:
#   1. ensures qemu-user-static is registered (so the arm64 image runs on x86)
#   2. pulls the builder image (or uses cached)
#   3. runs `make` inside the container with the repo mounted at /workspace
#
# IMPORTANT (verify before trusting the build): the aarch64 image must be able
# to produce armhf binaries. From inside the container check, in order:
#   arm-linux-gnueabihf-gcc --version        # cross compiler present?
#   dpkg --print-foreign-architectures       # is armhf multiarch enabled?
#   ls /usr/lib/arm-linux-gnueabihf/libSDL2* # armhf SDL2 present?
#   pkg-config --list-all | grep -i sdl
# If no armhf toolchain/SDL2 exists, an armhf builder image or sysroot is
# required.
#
# Usage:
#   build/docker-build.sh                 # full make
#   build/docker-build.sh shell           # interactive shell to probe toolchain
#   build/docker-build.sh make CROSS= ... # pass-through make args
# =============================================================================
set -euo pipefail

IMAGE="ghcr.io/monkeyx-net/portmaster-build-templates/portmaster-builder:aarch64-latest"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

run_in_container() {
	docker run --rm -it --platform=linux/arm64 \
		-v "$REPO_DIR":/workspace -w /workspace \
		"$IMAGE" "$@"
}

# 1. qemu registration. Only register if a trivial arm64 run fails.
if ! docker run --rm --platform=linux/arm64 "$IMAGE" true >/dev/null 2>&1; then
	echo ">> registering qemu-user-static for arm64 emulation..."
	docker run --rm --privileged multiarch/qemu-user-static --reset -p yes
fi

# 2. pull (cached after first time)
echo ">> pulling builder image (cached if already present)..."
docker pull --platform=linux/arm64 "$IMAGE"

# 3. dispatch
case "${1:-make}" in
	shell)
		run_in_container bash
		;;
	make)
		shift || true
		run_in_container bash -lc "make -j\$(nproc) $*"
		;;
	*)
		run_in_container bash -lc "$*"
		;;
esac
