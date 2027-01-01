#!/usr/bin/env bash
set -euo pipefail
root=$(realpath "$1")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
export HOME="$tmp" GIT_CONFIG_NOSYSTEM=1
mkdir -p repo/{tools/appimage,docs,controllers} assets
cp "$root"/tools/{prepare_release,sign_update}.sh repo/tools/
export AUDIO_MATRIX_SIGNING_KEY="$tmp/key"
openssl genpkey -algorithm ED25519 -out key
openssl pkey -in key -pubout -out repo/tools/appimage/update-key.pem
printf 'controller' > repo/controllers/example
printf 'guide' > repo/docs/controllers.md
git -C repo init -q
git -C repo add .
git -C repo -c user.name=Test -c user.email=test@example.invalid commit -qm fixture
git -C repo tag v1.0.0
for arch in x86_64 x86_64-v4; do
    file=Audio-Matrix-v1.0.0-$arch-glibc2.39.AppImage
    printf 'fixture' > "assets/$file"
    printf 'Filename: %s\nURL: %s\nLength: 7\nSHA-1: %s\n\n' "$file" "$file" \
        "$(sha1sum < "assets/$file" | cut -d ' ' -f1)" > "assets/$file.zsync"
done
repo/tools/prepare_release.sh v1.0.0 assets
[[ $(wc -l < assets/SHA256SUMS) == 7 ]]
[[ $(find assets -type f | wc -l) == 9 ]]
openssl pkeyutl -verify -rawin -pubin -inkey repo/tools/appimage/update-key.pem \
    -in assets/SHA256SUMS -sigfile assets/SHA256SUMS.sig
printf 'changed' > "assets/$file"
if repo/tools/prepare_release.sh v1.0.0 assets; then exit 1; fi
