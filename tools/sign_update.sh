#!/usr/bin/env bash
# Sign the image digest and the exact zsync instructions in one operation.
set -euo pipefail
image=${1:?Expected an AppImage path}
key=${2:?Expected the Ed25519 private key path}
public=${3:-$(dirname "$0")/appimage/update-key.pem}
file=${image##*/}
if [[ ! $file =~ ^Audio-Matrix-v[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?-x86_64(-v[234])?-glibc[0-9]+\.[0-9]+\.AppImage$ ]]; then
    echo "Unsupported release filename: $file" >&2
    exit 1
fi
channel=stable
if [[ -n ${BASH_REMATCH[1]} ]]; then channel=beta; fi
if ! grep -axFq "Filename: $file" "$image.zsync" || ! grep -axFq "URL: $file" "$image.zsync"; then
    echo "Missing or mismatched zsync control file" >&2
    exit 1
fi
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
openssl pkey -in "$key" -pubout -out "$work/public.pem"
if ! cmp -s "$public" "$work/public.pem"; then
    echo "Signing key does not match the trusted update key" >&2
    exit 1
fi
digest=$(sha256sum < "$image")
printf 'Audio-Matrix-Update-v1\n%s\n%s\n%s\n' "$channel" "$file" "${digest%% *}" > "$work/payload"
cat "$image.zsync" >> "$work/payload"
openssl pkeyutl -sign -rawin -inkey "$key" -in "$work/payload" -out "$work/signature"
[[ $(stat -c %s "$work/signature") == 64 ]] || { echo "Expected an Ed25519 key" >&2; exit 1; }
openssl pkeyutl -verify -rawin -pubin -inkey "$public" -in "$work/payload" -sigfile "$work/signature"
cat "$work/signature" "$work/payload" > "$image.update"
