#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo 'Usage: update-signature.sh sign VERSION PACKAGE PRIVATE_KEY | verify VERSION PACKAGE' >&2
  exit 2
}

[[ $# -ge 3 ]] || usage
mode=$1 version=$2 package=$3
[[ "$version" =~ ^[0-9]{1,9}\.[0-9]{1,9}\.[0-9]{1,9}$ ]] || usage
asset=$(basename -- "$package")
case "$asset" in
  "opensolarenergy-v${version}-arm64.apk"|"OpenSolarEnergy-${version}-x86_64.AppImage") ;;
  *) usage ;;
esac
root=$(dirname -- "$(dirname -- "$(realpath -- "$0")")")
public_key="$root/packaging/update-public-key.pem"
message=$(mktemp)
trap 'rm -f -- "$message"' EXIT
hash=$(sha256sum < "$package")
printf 'open-solar-energy-update-v1\n%s\n%s\n%s\n' "$version" "$asset" "${hash%% *}" > "$message"

case "$mode" in
  sign)
    [[ $# -eq 4 ]] || usage
    # Refuse to publish with a key that installed clients do not trust.
    diff -q "$public_key" <(openssl pkey -in "$4" -pubout) >/dev/null
    openssl pkeyutl -sign -inkey "$4" -rawin -in "$message" -out "$package.sig"
    ;;
  verify)
    [[ $# -eq 3 ]] || usage
    ;;
  *) usage ;;
esac
openssl pkeyutl -verify -pubin -inkey "$public_key" -rawin -in "$message" -sigfile "$package.sig"
