#!/usr/bin/env bash
# Provide the reviewed Gecko runtime for development builds and print its
# directory. The archive pinned in packaging/gecko-runtime.pin is downloaded
# once (or taken from --archive FILE, e.g. a USB backup), checked against the
# pinned SHA-256, extracted without trusting its tar paths, and checked
# against packaging/gecko-release.json. It lives outside the checkout, in
#   ${XDG_CACHE_HOME:-~/.cache}/dalinira/gecko-runtime/<sha256>/runtime
#
#   scripts/fetch-gecko-runtime.sh [--archive FILE]
set -euo pipefail
export LC_ALL=C

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PIN="$ROOT_DIR/packaging/gecko-runtime.pin"
archive=""
while [ $# -gt 0 ]; do
  case "$1" in
    --archive)
      [ $# -ge 2 ] || { echo "--archive needs a file" >&2; exit 2; }
      archive="$2"; shift ;;
    -h|--help) sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
  shift
done

url="$(sed -n 's/^url=//p' "$PIN")"
sha="$(sed -n 's/^sha256=//p' "$PIN")"
[[ "$sha" =~ ^[0-9a-f]{64}$ ]] || { echo "invalid sha256 in $PIN" >&2; exit 3; }
[[ "$url" =~ ^https://[A-Za-z0-9./_-]+\.tar\.zst$ ]] || { echo "invalid url in $PIN" >&2; exit 3; }

cache="${XDG_CACHE_HOME:-$HOME/.cache}/dalinira/gecko-runtime/$sha"
runtime="$cache/runtime"
if [ -f "$cache/complete" ] && [ -x "$runtime/firefox" ]; then
  echo "$runtime"
  exit 0
fi

mkdir -p -m 700 "$cache"
rm -rf "$runtime" "$cache/runtime.partial" "$cache/archive.partial"
if [ -n "$archive" ]; then
  [ -f "$archive" ] || { echo "no such archive: $archive" >&2; exit 3; }
  cp -- "$archive" "$cache/archive.partial"
else
  echo "[gecko] downloading the reviewed Gecko runtime: $url" >&2
  curl --fail --location --proto '=https' --tlsv1.2 --retry 2 \
    -o "$cache/archive.partial" "$url" >&2
fi
actual="$(sha256sum "$cache/archive.partial" | cut -d' ' -f1)"
if [ "$actual" != "$sha" ]; then
  rm -f "$cache/archive.partial"
  echo "Gecko runtime archive SHA-256 differs from $PIN (got $actual)" >&2
  exit 3
fi
python3 -I "$ROOT_DIR/tools/extract_gecko_runtime.py" "$cache/archive.partial" "$cache/runtime.partial" >&2
python3 -I "$ROOT_DIR/tools/check_gecko_release.py" "$cache/runtime.partial" >&2
mv "$cache/runtime.partial" "$runtime"
rm -f "$cache/archive.partial"
touch "$cache/complete"
echo "[gecko] runtime ready: $runtime" >&2
echo "$runtime"
