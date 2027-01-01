"""Exercise the real AppImageUpdate CLI without network access to GitHub or user services."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
import threading

root = Path(__file__).resolve().parents[1]
if not all(os.getenv(k) for k in ("APPIMAGETOOL", "APPIMAGE_RUNTIME", "APPIMAGEUPDATETOOL")):
    sys.exit(77)

def run(*args):
    subprocess.run(args, check=True, timeout=45)

class Images(BaseHTTPRequestHandler):
    transferred = 0

    def do_HEAD(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(image)))
        self.send_header("Accept-Ranges", "bytes")
        self.end_headers()

    def do_GET(self):
        if self.path != "/" + name:
            return self.send_error(404)
        match = re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
        if not match:
            return self.send_error(416)
        a, b = map(int, match.groups())
        b = min(len(image)-1, b)
        self.send_response(206)
        self.send_header("Content-Range", f"bytes {a}-{b}/{len(image)}")
        self.send_header("Content-Length", str(b-a+1))
        self.end_headers()
        self.wfile.write(image[a:b+1])
        Images.transferred += b-a+1

with tempfile.TemporaryDirectory() as tmp:
    os.chdir(tmp)
    os.environ.update(ARCH="x86_64", APPIMAGE_EXTRACT_AND_RUN="1")
    run("openssl", "genpkey", "-algorithm", "ED25519", "-out", "key")
    run("openssl", "pkey", "-in", "key", "-pubout", "-out", "public")
    run("openssl", "genpkey", "-algorithm", "ED25519", "-out", "other-key")
    run("openssl", "pkey", "-in", "other-key", "-pubout", "-out", "other-public")
    Path("app").mkdir()
    Path("app/AppRun").write_text("#!/bin/sh\nexit 1\n")
    Path("app/AppRun").chmod(0o755)
    assets = root / "tools/appimage"
    Path("app/audio-matrix.desktop").write_bytes((assets / "audio-matrix.desktop").read_bytes())
    run("rsvg-convert", "-w", "64", "-o", "app/audio-matrix.png", assets / "audio-matrix.svg")
    name = "Audio-Matrix-v1.1.0-x86_64-glibc2.30.AppImage"
    for target in ("old.AppImage", name):
        Path("app/version").write_text(target)
        run(os.environ["APPIMAGETOOL"], "--runtime-file", os.environ["APPIMAGE_RUNTIME"], "--no-appstream",
            "-u", "zsync|https://example.invalid/unused.zsync", "app", target)
    run(root / "tools/sign_update.sh", name, "key")
    image = Path(name).read_bytes()
    old = Path("old.AppImage").read_bytes()
    with ThreadingHTTPServer(("127.0.0.1", 0), Images) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        run(sys.argv[1], "public", Path("old.AppImage").resolve(), name, os.environ["APPIMAGEUPDATETOOL"],
            f"http://127.0.0.1:{server.server_port}/{name}")
        server.shutdown()
    assert 0 < Images.transferred < len(image)
    assert Path("old.AppImage").read_bytes() == old
    print("Fetched", Images.transferred, "bytes for", len(image), "byte AppImage")
