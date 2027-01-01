#pragma once

struct ToolbarSpacing {
    int group, inner;
    bool compact;

    static ToolbarSpacing forWidth(int width, bool bothOutputs) {
        return width < (bothOutputs ? 1020 : 760) ? ToolbarSpacing{10, 4, true} : ToolbarSpacing{16, 6, false};
    }
};
