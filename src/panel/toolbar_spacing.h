#pragma once

struct ToolbarSpacing {
    int gap;
    bool compact;

    static ToolbarSpacing forWidth(int width, bool bothOutputs) {
        return width < (bothOutputs ? 1020 : 760) ? ToolbarSpacing{4, true} : ToolbarSpacing{6, false};
    }
};
