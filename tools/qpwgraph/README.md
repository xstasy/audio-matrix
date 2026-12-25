This local qpwgraph 1.1.0 build adds View → Stereo ports only (Ctrl+Alt+S). The filter affects the canvas, preserving the underlying graph and patchbay. Hidden channels are independent of any links edited on the visible FL/FR ports. Switch to full view to edit surround links.

Rebuild from https://github.com/rncbc/qpwgraph/archive/refs/tags/v1.1.0.tar.gz by applying stereo.patch with patch -p1 at the source root. Run cmake -S . -B build and cmake --build build. Copy build/src/qpwgraph beside this file. The stock executable remains /usr/bin/qpwgraph.
