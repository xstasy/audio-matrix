#!/usr/bin/env bash
set -euo pipefail
sign=$(realpath "$1")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
openssl genpkey -algorithm ED25519 -out key
openssl pkey -in key -pubout -out pub
for entry in 'v1.0.0 x86_64 stable' 'v1.1.0-beta.3 x86_64-v4 beta'; do
    read -r tag arch channel <<< "$entry"
    file=Audio-Matrix-$tag-$arch-glibc2.39.AppImage
    printf 'image\0data' > "$file"
    printf 'Filename: %s\nURL: %s\n\n\0\1' "$file" "$file" > "$file.zsync"
    # The default must reject an unrelated key before emitting any update file.
    if "$sign" "$file" key || [[ -e $file.update ]]; then exit 1; fi
    "$sign" "$file" key pub
    head -c 64 "$file.update" > signature
    tail -c +65 "$file.update" > payload
    openssl pkeyutl -verify -rawin -pubin -inkey pub -sigfile signature -in payload
    digest=$(sha256sum < "$file")
    { printf 'Audio-Matrix-Update-v1\n%s\n%s\n%s\n' "$channel" "$file" "${digest%% *}"; cat "$file.zsync"; } | cmp - payload
    printf 'tampered' >> payload
    if openssl pkeyutl -verify -rawin -pubin -inkey pub -sigfile signature -in payload; then exit 1; fi
    printf 'URL: other\n' > "$file.zsync"
    if "$sign" "$file" key pub; then exit 1; fi
done
