#pragma once
#include <functional>

class QMenu;
class QScreen;
class QWidget;

namespace Viz {
QMenu *fullscreenMenu(QWidget *parent, std::function<void(QScreen *)> choose);
}
