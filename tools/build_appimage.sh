#!/usr/bin/env bash
set -euo pipefail
shopt -s nullglob
umask 022

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
assets="$source_dir/tools/appimage"
build_dir=${CMAKE_BUILD_DIR:-"$source_dir/build/appimage-cmake"}
release_dir=${1:-"$source_dir/build/release"}
version=${AUDIO_MATRIX_VERSION:-$(git -C "$source_dir" describe --tags --always --dirty)}
[[ $version =~ ^[a-zA-Z0-9.+_-]+$ ]] || { echo "Invalid version" >&2; exit 1; }
linuxdeploy=${LINUXDEPLOY:-linuxdeploy}
appimagetool=${APPIMAGETOOL:-appimagetool}
sofa_data=${MATRIX_SOFA_DATA:-/usr/share/libmysofa/MIT_KEMAR_normal_pinna.sofa}

for tool in "$linuxdeploy" "$appimagetool" "${QMAKE6:-qmake6}" rsvg-convert; do
    if ! command -v "$tool" >/dev/null; then
        printf 'Required AppImage build tool is missing: %s\n' "$tool" >&2
        exit 1
    fi
done

appimagetool=$(realpath "$(command -v "$appimagetool")")
signing_key=${AUDIO_MATRIX_SIGNING_KEY:-}
release=${AUDIO_MATRIX_RELEASE:-0}
if [[ -n $signing_key ]]; then release=1; fi
if [[ $release == 1 ]]; then
    [[ $version =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?$ ]] || {
        echo "Set AUDIO_MATRIX_VERSION to a release tag" >&2; exit 1;
    }
    openssl pkey -pubin -in "$assets/update-key.pem" -text -noout | grep -qi ED25519
    updater=${APPIMAGEUPDATETOOL:?Provide the pinned AppImageUpdate CLI AppImage for signed releases}
    expected=d976cdac667b03dee8cb23fb95ef74b042c406c5cbab3ff294d2b16efeaff84f
    [[ $(sha256sum < "$updater" | cut -d ' ' -f 1) == "$expected" ]] || {
        echo "Unexpected appimageupdatetool digest" >&2; exit 1;
    }
fi

cmake -S "$source_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --config Release --target panel voice

mkdir -p -- "$release_dir"
release_dir=$(cd -- "$release_dir" && pwd)
staging=$(mktemp -d -- "$release_dir/.appimage.XXXXXXXX")
trap 'rm -rf -- "$staging"' EXIT
appdir="$staging/AudioMatrix.AppDir"
backend="$appdir/usr/share/audio-matrix"
voice_plugin="$appdir/usr/lib/audio-matrix/voice.so"
install -d "$appdir/usr/bin" "$backend"
install -m 644 "$assets"/*.service "$source_dir/10-channels.conf" "$backend/"
install -m 644 "$source_dir/docs/visual-socket.md" "$backend/"
install -m 644 "$sofa_data" "$backend/MIT_KEMAR_normal_pinna.sofa"
install -d "$backend/vocal-cues"
install -m 644 "$source_dir/third_party/onnxruntime/LICENSE" "$backend/vocal-cues/ONNX-Runtime-LICENSE"
install -m 644 "$source_dir"/third_party/vocal-cues/{q8.vcbin,q4.vcbin,LICENSE,Apache-2.0.txt,README.md} "$backend/vocal-cues/"
install -D -m 755 "$build_dir/voice.so" "$voice_plugin"
install -D -m 755 "$build_dir/participant-filter.so" "$appdir/usr/lib/audio-matrix/participant-filter.so"
"$build_dir/audio-matrix-helper" make-config "$source_dir/matrix.conf" "$backend/matrix.conf"
chmod 644 "$backend/matrix.conf"
printf '[Paths]\nPrefix=..\nPlugins=lib/qt6/plugins\n' > "$appdir/usr/bin/qt.conf"
rsvg-convert -w 256 -h 256 -o "$staging/audio-matrix.png" "$assets/audio-matrix.svg"

qt_plugins=$("${QMAKE6:-qmake6}" -query QT_INSTALL_PLUGINS)
bundled_plugins="$appdir/usr/lib/qt6/plugins"
plugin_args=()
for plugin in "$qt_plugins"/platforms/libq{offscreen,xcb}.so \
              "$qt_plugins"/platforms/libqwayland*.so \
              "$qt_plugins"/wayland-shell-integration/libxdg-shell.so \
              "$qt_plugins"/wayland-decoration-client/libbradient.so \
              "$qt_plugins"/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so \
              "$qt_plugins"/xcbglintegrations/*.so \
              "$qt_plugins"/imageformats/libq{svg,jpeg,webp,gif}.so \
              "$qt_plugins"/iconengines/libqsvgicon.so \
              "$qt_plugins"/tls/libqopensslbackend.so; do
    if [[ -f "$plugin" ]]; then
        bundled_plugin="$bundled_plugins/${plugin#"$qt_plugins/"}"
        install -D -m 755 "$plugin" "$bundled_plugin"
        plugin_args+=(--deploy-deps-only "$bundled_plugin")
    fi
done
if [[ ! -f "$bundled_plugins/tls/libqopensslbackend.so" ]]; then
    printf 'Required Qt 6 OpenSSL backend plugin is missing.\n' >&2
    exit 1
fi
# Some Qt builds load OpenSSL dynamically, so linuxdeploy cannot infer these dependencies.
openssl_libdir=$(pkg-config --variable=libdir openssl)
openssl_version=$(pkg-config --modversion openssl)
openssl_major=${openssl_version%%.*}
openssl_args=()
for library in "$openssl_libdir"/lib{ssl,crypto}.so."$openssl_major"; do
    if [[ -f "$library" ]]; then
        openssl_args+=(--library "$library")
    fi
done
for plugin in libqoffscreen.so libqxcb.so; do
    if [[ ! -f "$bundled_plugins/platforms/$plugin" ]]; then
        printf 'Required Qt 6 platform plugin is missing: %s\n' "$plugin" >&2
        exit 1
    fi
done

# libpipewire looks for SPA and PipeWire modules in distro-specific paths.
# Use the host library with the host modules, including in installed services.
export APPIMAGE_EXTRACT_AND_RUN=1
NO_STRIP=1 "$linuxdeploy" --appdir "$appdir" --verbosity 2 \
    --exclude-library 'libpipewire-0.3.so*' \
    --executable "$build_dir/panel" "${plugin_args[@]}" \
    --executable "$build_dir/audio-matrix-effects" \
    --executable "$build_dir/audio-matrix-participant" \
    --executable "$build_dir/audio-matrix-helper" \
    "${openssl_args[@]}" \
    --deploy-deps-only "$voice_plugin" \
    --desktop-file "$assets/audio-matrix.desktop" --icon-file "$staging/audio-matrix.png" \
    --custom-apprun "$assets/AppRun"

if [[ -n $(find "$appdir" -name 'libpipewire-0.3.so*' -print -quit) ]]; then
    printf 'AppImage must use the host PipeWire library. Check the linuxdeploy exclusion.\n' >&2
    exit 1
fi

# Mark the build host's libc and any higher x86 ISA required by its packages.
arch=$(uname -m)
isa=$(find "$appdir/usr" -type f \( -name 'panel' -o -name 'audio-matrix-helper' -o -name '*.so' -o -name '*.so.*' \) \
    -exec readelf -n {} + | awk '/x86 ISA needed:/ {
        for (level = 4; level >= 2 && level > max; level--) {
            if ($0 ~ ("x86-64-v" level "([^0-9]|$)")) max = level
        }
    } END { if (max) print "-v" max }')
glibc=$(getconf GNU_LIBC_VERSION)
image="Audio-Matrix-$version-$arch$isa-glibc${glibc#* }.AppImage"
printf '%s\n' "$version" "$arch$isa" "${glibc#* }" > "$backend/build-info"

update_args=()
if [[ $release == 1 ]]; then
    # Builders only need the public key. Sign on the release host afterwards.
    install -m644 "$assets/update-key.pem" "$backend/update-key.pem"
    install -Dm755 "$updater" "$appdir/usr/libexec/appimageupdatetool.AppImage"
    update_args=(-u "gh-releases-zsync|xstasy|audio-matrix|latest|Audio-Matrix-*-$arch$isa-glibc*.AppImage.zsync")
fi

(cd "$appdir" && find usr -type f -print0 | sort -z | xargs -0 sha256sum) \
    | sha256sum | cut -d ' ' -f 1 > "$staging/bundle-id"
mv -- "$staging/bundle-id" "$backend/bundle-id"

runtime=()
if [[ -n ${APPIMAGE_RUNTIME:-} ]]; then
    runtime=(--runtime-file "$(realpath "$APPIMAGE_RUNTIME")")
fi
# zsyncmake writes its control file in the working directory.
(cd "$staging" && ARCH="$arch" "$appimagetool" --no-appstream "${runtime[@]}" "${update_args[@]}" "$appdir" "$image")
if [[ -n $signing_key ]]; then
    "$source_dir/tools/sign_update.sh" "$staging/$image" "$signing_key"
    mv -- "$staging/$image.update" "$release_dir/"
fi
if [[ $release == 1 ]]; then
    mv -- "$staging/$image.zsync" "$release_dir/"
fi
mv -f -- "$staging/$image" "$release_dir/$image"
printf '\n%s\n' "$release_dir/$image"
