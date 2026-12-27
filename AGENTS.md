# Audio Matrix project rules

## Git commits

- Make a separate Git commit for every feature and every bug fix, including when several are requested together.
- Keep each commit focused on one change. Include the implementation, tests, and documentation for that change. Review the staged diff before committing to catch unrelated edits.
- Commit release-only changes separately after the individual features and fixes are committed.

## Update the taskbar app

- After changing Audio Matrix, build and test the final revision, then update the installed taskbar AppImage so the user can try it immediately. Rebuilding `build/panel` alone leaves the pinned launcher on the old version.
- Package with `tools/build_appimage.sh` and verify the new AppImage. Back up the installed copy before replacing it. Preserve the user's settings and routes.
- Run the new AppImage with `--appimage-extract-and-run --install-services --defer-audio-restart`, then with `--appimage-extract-and-run --install-desktop`. Keep the active audio graph and defaults services running. If a change requires a disruptive restart, explain why and ask first.
- Quit the old resident controller with `--quit` if it is running. Closing the window leaves it in the tray. Relaunch through the pinned `audio-matrix.desktop` entry and verify that the running panel matches the new package. Report any installation or verification failure.
