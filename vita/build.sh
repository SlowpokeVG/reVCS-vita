#!/usr/bin/env bash
# The same build entry point is used locally and on GitHub Actions.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
bash vita/toolchain/bootstrap.sh
source "${VITA_DEPS_DIR:-$root/.vita-deps}/env.sh"
version=$(cat vita/RELEASE_VERSION)
[[ "$version" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || { echo 'Invalid vita/RELEASE_VERSION' >&2; exit 1; }
exec python3 -u vita/build.py "$root" "$root/build-release" "$version"
