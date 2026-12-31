# Audio Matrix project rules

## Git commits

- Make a separate Git commit for every feature and every bug fix, including when several are requested together.
- Keep each commit focused on one change. Include the implementation, tests, and documentation for that change. Review the staged diff before committing to catch unrelated edits.
- Commit release-only changes separately after the individual features and fixes are committed.

## GitHub releases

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
