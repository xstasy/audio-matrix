#pragma once
#include "visual_catalog.h"

namespace Viz {
struct PaintPalette {
    QString name;
    std::array<QColor, 3> colors;
    void apply(Look &look) const {
        look.color = colors[0];
        look.second = colors[1];
        look.third = colors[2];
    }
};

inline QList<PaintPalette> paintPalettes(const Look &base) {
    return {
        {"Gold · Copper · Silver", {base.color, base.second, base.third}},
        {"Teal · Violet · Gold", {QColor("#12b9ac"), QColor("#985bed"), base.color}},
        {"Ruby · Sapphire · Emerald", {QColor("#e02e54"), QColor("#376cef"), QColor("#17bf81")}},
        {"Deep gold · Champagne", {QColor("#d7ba68"), QColor("#b68a37"), QColor("#f2dfa6")}},
        {"Garnet · Copper · Pearl", {QColor("#862013"), QColor("#ca793d"), QColor("#f5e8d5")}},
        {"Malachite · Jade · Pearl", {QColor("#315c28"), QColor("#83a367"), QColor("#f4efdc")}},
    };
}
} // namespace Viz
