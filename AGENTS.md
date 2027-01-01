# Audio Matrix project rules

## Git commits

- Make a separate Git commit for every feature and every bug fix, including when several are requested together.
- Keep each commit focused on one change. Include the implementation, tests, and documentation for that change. Review the staged diff before committing to catch unrelated edits.
- Commit release-only changes separately after the individual features and fixes are committed.

## GitHub releases

### Signing key

- Reuse the v0.8.0 Ed25519 key for both CPU builds on every stable release and prerelease. If the key is missing or mismatched, stop and report it. Never generate a replacement key or publish unsigned builds.
- Keep the private key at `~/.config/audio-matrix-release/ed25519.pem` on the signing host (directory mode `0700`, file mode `0600`). `AUDIO_MATRIX_SIGNING_KEY` may point only to the same key. Never print, commit, bundle or upload the private key.
- Verify that the signing key’s public half, the tag’s `tools/appimage/update-key.pem` and each AppImage’s `usr/share/audio-matrix/update-key.pem` match the v0.8.0 public key. Its SHA-256 fingerprint over DER is `8b1665c51eeb9e3afa6cc142ce85b79f90ce5ac5fd5d44980c2cafbe6a5ebc62`.

### Build and sign

1. Include the release entry in the tagged `CHANGELOG.md`. Follow [the signing procedure](docs/updates.md#prepare-a-github-release) to build and test both `x86_64` and `x86_64-v4` from that tag.
2. On each builder, unset `AUDIO_MATRIX_SIGNING_KEY`. Set `AUDIO_MATRIX_RELEASE=1`, `AUDIO_MATRIX_VERSION` to the tag and `APPIMAGEUPDATETOOL` to the pinned CLI AppImage. Run `tools/build_appimage.sh`.
3. Collect both tested AppImages and their matching `.zsync` files in a clean directory. On the signing host, run `tools/prepare_release.sh "$tag" "$asset_dir"` from the tagged checkout.

### Publish and verify

- Upload all nine files to the GitHub draft without renaming them.
  - For **each** CPU build, include the `.AppImage`, its `.AppImage.zsync` and its signed `.AppImage.update`.
  - Include `Audio-Matrix-<tag>-Stream-Deck-plugins.zip`, `SHA256SUMS` and `SHA256SUMS.sig` once per release.
- Verify both update signatures and the signed checksums. Compare all nine GitHub asset names, sizes and SHA-256 digests with the local files. Block publication if any check fails or any file is missing.
- Mark alpha, beta and RC tags as prereleases. After publishing, verify public downloads, update discovery and signature verification for both CPU builds.

### Fluxer patcher

- Include a direct download for the latest published Fluxer Audio Matrix Patcher AppImage in every release’s Downloads section, even when the patcher shipped with an older release. Check the published assets and verify the download before publishing.
- Keep the download and matching source links in `docs/participants.md#latest-fluxer-patcher` current. Also link to that section on `main` from every release so readers can find newer patchers later.

## Test scope

- Build the affected targets and run the smallest set of tests that covers the change. Use focused CTest selections such as `ctest --test-dir build --output-on-failure -R '^visual_settings$'` or a component's check target. Include affected integrations when a shared interface changes.
- Do not run the whole suite for each edit, commit, or routine taskbar update. Expand coverage when a failure warrants it, when the change cuts across subsystems, for a release, or when requested. If a full run is warranted, do it once on the final revision and target any follow-up checks.
- In parallel work, coordinate test ownership so agents avoid repeating the same checks. Report what ran, any failures or skips, and relevant gaps. Keep the final build, package verification and installed-app checks below.

## Update the taskbar app

- After changing Audio Matrix, build and test the final revision, then update the installed taskbar AppImage so the user can try it immediately. Rebuilding `build/panel` alone leaves the pinned launcher on the old version.
- Package with `tools/build_appimage.sh` and verify the new AppImage. Back up the installed copy before replacing it. Preserve the user's settings and routes.
- Run the new AppImage with `--appimage-extract-and-run --install-services --defer-audio-restart`, then with `--appimage-extract-and-run --install-desktop`. Keep the active audio graph and defaults services running. If a change requires a disruptive restart, explain why and ask first.
- Quit the old resident controller with `--quit` if it is running. Closing the window leaves it in the tray. Relaunch through the pinned `audio-matrix.desktop` entry and verify that the running panel matches the new package. Report any installation or verification failure.
