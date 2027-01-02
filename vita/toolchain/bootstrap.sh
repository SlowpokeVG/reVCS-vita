#!/usr/bin/env bash
# Pinned Linux x86-64 tools. Does not modify system packages or another SDK.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
deps=$(realpath -m "${VITA_DEPS_DIR:-$root/.vita-deps}")
[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || { echo 'Use Linux x86-64 (Ubuntu 24.04 or newer).' >&2; exit 1; }
mkdir -p "$deps"
mapfile -t locked < <(python3 - "$here/lock.json" <<'PY'
import json, sys
lock = json.load(open(sys.argv[1]))
for section, keys in [('sdk', ('url', 'sha256')), ('vitagl', ('repository', 'commit')),
                      ('zlib', ('repository', 'commit')), ('host_libzip', ('url', 'sha256'))]:
    for key in keys:
        print(lock[section][key])
PY
)

download() {
  local url=$1 sha=$2 output=$3
  if [[ ! -f "$output" ]]; then
    curl --fail --silent --show-error --location --retry 3 "$url" --output "$output.part"
    printf '%s  %s\n' "$sha" "$output.part" | sha256sum --check -
    mv "$output.part" "$output"
  fi
  printf '%s  %s\n' "$sha" "$output" | sha256sum --check -
}

checkout() {
  local remote=$1 commit=$2 destination=$3
  if [[ ! -d "$destination" ]]; then
    local stage
    stage=$(mktemp -d "$deps/source.XXXXXXXX")
    git init -q "$stage"
    git -C "$stage" remote add origin "$remote"
    # A patch change needs a clean working tree, but not a new network
    # download. Reuse only committed objects matching the pinned revision.
    local cached source=origin
    for cached in "${destination%-*}"-*; do
      if [[ -d "$cached/.git" && $(git -C "$cached" rev-parse HEAD) == "$commit" ]]; then
        source=$cached
        break
      fi
    done
    git -C "$stage" fetch -q --depth=1 --no-tags "$source" "$commit"
    git -C "$stage" checkout -q --detach FETCH_HEAD
    [[ $(git -C "$stage" rev-parse HEAD) == "$commit" ]]
    mv "$stage" "$destination"
  fi
  [[ $(git -C "$destination" rev-parse HEAD) == "$commit" ]]
}

export VITASDK="$deps/sdk-${locked[1]:0:12}"
if [[ ! -f "$VITASDK/.ready" ]]; then
  archive="$deps/vitasdk-linux-x64.tar.xz"
  if [[ ! -f "$archive" ]]; then
    for part in 00 01; do
      curl --fail --silent --show-error --location --retry 3 "${locked[0]}.part-$part" --output "$archive.part-$part"
    done
    cat "$archive.part-00" "$archive.part-01" > "$archive.part"
    printf '%s  %s\n' "${locked[1]}" "$archive.part" | sha256sum --check -
    mv "$archive.part" "$archive"
    rm "$archive.part-00" "$archive.part-01"
  fi
  printf '%s  %s\n' "${locked[1]}" "$archive" | sha256sum --check -
  stage=$(mktemp -d "$deps/sdk.XXXXXXXX")
  tar -xJf "$archive" -C "$stage"
  touch "$stage/vitasdk/.ready"
  mv "$stage/vitasdk" "$VITASDK"
  rmdir "$stage"
fi
export PATH="$VITASDK/bin:$PATH"
arm-vita-eabi-g++ --version | head -1

# The pinned SDK's packer uses libzip.so.4. Keep it local, also on Debian 13.
zipdir="$deps/libzip-${locked[7]:0:12}"
if [[ ! -f "$zipdir/usr/lib/x86_64-linux-gnu/libzip.so.4" ]]; then
  download "${locked[6]}" "${locked[7]}" "$deps/libzip4.deb"
  dpkg-deb -x "$deps/libzip4.deb" "$zipdir"
fi
export LD_LIBRARY_PATH="$zipdir/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

signature=$(python3 - "$here" <<'PY'
import hashlib, pathlib, sys
root = pathlib.Path(sys.argv[1])
print(hashlib.sha256(b''.join((root / name).read_bytes() for name in
      ('bootstrap.sh', 'lock.json', 'vitagl-direct.patch', 'vitagl-scenes.patch', 'vitagl-refresh.patch',
       'vitagl-halves.patch', 'vitagl-display.patch', 'vitagl-safety.patch'))).hexdigest()[:16])
PY
)
graphics="$deps/graphics-$signature"
if [[ ! -f "$graphics/.ready" ]]; then
  checkout "${locked[2]}" "${locked[3]}" "$deps/vitagl-$signature"
  src="$deps/vitagl-$signature"
  # Always from the pinned files: each patch is made on top of the ones before
  git -C "$src" checkout -q -- .
  for patch in direct scenes refresh halves display safety; do git -C "$src" apply "$here/vitagl-$patch.patch"; done
  echo 'Building vitaGL a226645 + shader cache + direct, scenes, refresh, halves, display and safety patches'
  if ! make -C "$src" -j"${JOBS:-4}" HAVE_SHADER_CACHE=1 HAVE_SHARK_LOG=1 NO_SPLASHSCREEN=1 > "$deps/vitagl-build.log" 2>&1; then
    tail -60 "$deps/vitagl-build.log"
    exit 1
  fi
  mkdir -p "$graphics/source"
  cp "$src/libvitaGL.a" "$graphics/"
  cp "$src/source/vitaGL.h" "$graphics/source/"
  touch "$graphics/.ready"
fi
zlib="$deps/zlib-${locked[5]:0:12}"
checkout "${locked[4]}" "${locked[5]}" "$zlib"

{
  printf 'export VITASDK=%q\n' "$VITASDK"
  printf 'export REVCS_VITAGL=%q\n' "$graphics"
  printf 'export REVCS_ZLIB=%q\n' "$zlib"
  printf 'export PATH="$VITASDK/bin:$PATH"\n'
  printf 'export LD_LIBRARY_PATH=%q' "$zipdir/usr/lib/x86_64-linux-gnu"
  printf '${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\n'
} > "$deps/env.sh"
echo "Build dependencies ready: $deps/env.sh"
