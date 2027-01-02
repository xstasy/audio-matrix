#pragma once
#include "../voice/cue_processor.h"
#include <QString>
#include <functional>
class QPushButton;
class DeepFilterDownload;
namespace cues {
QString modelStatus(int model);
void bindDialog(QPushButton *button, QString voice, bool mic, DeepFilterDownload *download,
                std::function<Settings()> read, std::function<void(Settings)> save,
                std::function<int()> active);
} // namespace cues
