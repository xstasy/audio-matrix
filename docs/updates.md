# AppImage release signing

The default [packaging command](development.md#release-constraints) makes a local build. Giving a local build a release version does not enable installation of updates.

The first signed version is **v0.8.0**. Install it once from GitHub to enable future updates. Both CPU builds use the same [Ed25519 public key](../tools/appimage/update-key.pem). Its SHA-256 fingerprint over the DER public key is `8b1665c51eeb9e3afa6cc142ce85b79f90ce5ac5fd5d44980c2cafbe6a5ebc62`.

## Verify a release manually

Download the public key, `SHA256SUMS`, `SHA256SUMS.sig` and your chosen AppImage into one directory. Compare the fingerprint with a trusted copy. With OpenSSL 3 or newer, verify the signature and check the downloaded files.

```sh
openssl pkey -pubin -in update-key.pem -outform DER | sha256sum
openssl pkeyutl -verify -rawin -pubin -inkey update-key.pem -in SHA256SUMS -sigfile SHA256SUMS.sig
sha256sum --ignore-missing -c SHA256SUMS
```

## Prepare a GitHub release

Keep the private key on the signing host in `~/.config/audio-matrix-release/ed25519.pem` (directory mode 0700, file mode 0600) or set `AUDIO_MATRIX_SIGNING_KEY` on that host. Back it up securely offline. Losing or replacing it requires another manual installation to establish trust. Never put it in the repository, build output or uploaded assets.

Build the same tagged source on the general and native builders with an appimagetool that includes zsyncmake and the [AppImageUpdate CLI for x86-64](https://github.com/AppImageCommunity/AppImageUpdate/releases/download/2.0.0-alpha-1-20251018/appimageupdatetool-x86_64.AppImage). The build checks the CLI digest. Only the public key and CLI ship inside the official AppImage.

```sh
export APPIMAGEUPDATETOOL=/path/to/appimageupdatetool-x86_64.AppImage
unset AUDIO_MATRIX_SIGNING_KEY
export AUDIO_MATRIX_RELEASE=1
export AUDIO_MATRIX_VERSION=v1.2.3
tools/build_appimage.sh
```

For a prerelease, use a tag such as `v1.2.3-beta.1` and mark it as a prerelease on GitHub. The supported suffixes are `-alpha.N`, `-beta.N` and `-rc.N`.

On the signing host, collect the two tested AppImages and both matching `.zsync` files in a clean directory. Confirm the embedded `usr/share/audio-matrix/update-key.pem` matches the tagged public key. From the tagged checkout, run the following with the same version as the builds.

```sh
tools/prepare_release.sh "$AUDIO_MATRIX_VERSION" /path/to/assets
```

This checks the tag’s key and zsync metadata, signs each `.AppImage.update`, archives the Stream Deck plugins from the tag and signs the checksums. Upload all nine files to a GitHub release draft with unchanged names. Verify their digests before publishing. Include the version’s entry in `CHANGELOG.md` at the same tag. Follow the [release download requirements](../AGENTS.md#github-releases) for the Fluxer patcher.

The first 64 bytes of the update file are the Ed25519 signature of the remaining bytes. The signed portion contains four newline-terminated fields (format, channel, exact image filename, SHA-256 digest) followed by the original zsync control file. The filename binds the version, CPU and glibc baseline. The app verifies both the signed transfer instructions and the final AppImage. An old installation without a trusted public key must upgrade manually to the first signed build.

## Testing a transfer

Set `APPIMAGETOOL`, `APPIMAGE_RUNTIME` and `APPIMAGEUPDATETOOL` to absolute paths. Build `update_transfer_test` and run `ctest --test-dir build --output-on-failure -R '^update_transfer$'`. The test creates two disposable AppImages and signing keys. It checks signature failures, downgrade prevention, interruption and partial transfer over loopback. It skips when the packaging tools are unspecified.

The panel feeds verified zsync instructions to AppImageUpdate through a temporary loopback URL with a random path. This keeps the CLI from fetching a second copy of the instructions. It reads a copy of the current AppImage and downloads missing ranges from the release. Only an image matching the signed SHA-256 digest can proceed to installation.
