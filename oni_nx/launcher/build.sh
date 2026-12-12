#!/bin/sh
HERE="$(cd "$(dirname "$0")" && pwd)"
LAUNCHER_DIR="$HERE" PAYLOAD=oni_nx exec "$HERE/../runtime/launcher/build.sh" "$@"
