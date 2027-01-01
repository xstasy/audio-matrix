#!/usr/bin/env bash
# Run on the signing host with two trusted build outputs and their zsync files.
set -euo pipefail
shopt -s nullglob
tag=${1:?Expected a release tag}
dir=$(realpath "${2:?Expected an asset directory}")
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
key=${AUDIO_MATRIX_SIGNING_KEY:-$HOME/.config/audio-matrix-release/ed25519.pem}
key=$(realpath "$key")
public="$root/tools/appimage/update-key.pem"
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?$ ]] || exit 1
git -C "$root" show "refs/tags/$tag:tools/appimage/update-key.pem" | cmp - "$public"
cd "$dir"
general=("Audio-Matrix-$tag-x86_64-glibc"*.AppImage)
native=("Audio-Matrix-$tag-x86_64-v4-glibc"*.AppImage)
if ((${#general[@]} != 1 || ${#native[@]} != 1)); then
    echo "Expected one general and one x86-64-v4 AppImage for $tag" >&2
    exit 1
fi
files=()
for image in "${general[0]}" "${native[0]}"; do
    # Catch stale control files before authenticating their contents.
    grep -axFq "Length: $(stat -c %s "$image")" "$image.zsync"
    grep -axFq "SHA-1: $(sha1sum < "$image" | cut -d ' ' -f1)" "$image.zsync"
    "$root/tools/sign_update.sh" "$image" "$key"
    files+=("$image" "$image.zsync" "$image.update")
done
plugins="Audio-Matrix-$tag-Stream-Deck-plugins.zip"
git -C "$root" archive --format=zip -o "$dir/$plugins" "refs/tags/$tag" controllers docs/controllers.md
sha256sum "${files[@]}" "$plugins" > SHA256SUMS
openssl pkeyutl -sign -rawin -inkey "$key" -in SHA256SUMS -out SHA256SUMS.sig
openssl pkeyutl -verify -rawin -pubin -inkey "$public" -in SHA256SUMS -sigfile SHA256SUMS.sig
sha256sum -c SHA256SUMS
