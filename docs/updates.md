# AppImage release signing

The default [packaging command](development.md#release-constraints) makes a local build. Giving a local build a release version does not enable installation of updates.

For an official release, supply an Ed25519 private key from the release environment. Generate it once with `openssl genpkey -algorithm ED25519 -out /secure/path/release.pem` under a restrictive umask. Keep it outside the checkout and build output. Use the same protected key for both CPU builds and subsequent releases. Changing the key requires a manual installation to establish trust again.

Use the [AppImageUpdate CLI for x86-64](https://github.com/AppImageCommunity/AppImageUpdate/releases/download/2.0.0-alpha-1-20251018/appimageupdatetool-x86_64.AppImage). The build checks its SHA-256 digest. Use an appimagetool with zsyncmake available. The public key and CLI ship inside the official AppImage.

```sh
export APPIMAGEUPDATETOOL=/path/to/appimageupdatetool-x86_64.AppImage
export AUDIO_MATRIX_SIGNING_KEY=/secure/path/release.pem
export AUDIO_MATRIX_VERSION=v1.2.3
tools/build_appimage.sh
```

For a prerelease, use a tag such as `v1.2.3-beta.1` and mark it as a prerelease on GitHub. The supported suffixes are `-alpha.N`, `-beta.N` and `-rc.N`.

Publish the AppImage, its matching `.AppImage.zsync` and `.AppImage.update` files together for **each** CPU build. Keep the filenames unchanged. Include the version’s entry in `CHANGELOG.md` at the same tag. Follow the [release download requirements](../AGENTS.md#github-releases) for the Fluxer patcher.

The first 64 bytes of the update file are the Ed25519 signature of the remaining bytes. The signed portion contains four newline-terminated fields (format, channel, exact image filename, SHA-256 digest) followed by the original zsync control file. The filename binds the version, CPU and glibc baseline. The app verifies both the signed transfer instructions and the final AppImage. An old installation without a trusted public key must upgrade manually to the first signed build.

## Testing a transfer

Set `APPIMAGETOOL`, `APPIMAGE_RUNTIME` and `APPIMAGEUPDATETOOL` to absolute paths. Build `update_transfer_test` and run `ctest --test-dir build --output-on-failure -R '^update_transfer$'`. The test creates two disposable AppImages and signing keys. It checks signature failures, downgrade prevention, interruption and partial transfer over loopback. It skips when the packaging tools are unspecified.

The panel feeds verified zsync instructions to AppImageUpdate through a temporary loopback URL with a random path. This keeps the CLI from fetching a second copy of the instructions. It reads a copy of the current AppImage and downloads missing ranges from the release. Only an image matching the signed SHA-256 digest can proceed to installation.
