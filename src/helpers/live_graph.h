#pragma once
#include <QJsonObject>
#include <QStringList>

namespace Matrix {
bool liveGraphRunning();
int graphServiceCommand(const QStringList &args);
int layoutApplyCommand(const QStringList &args);
QString filterConfig(QString source);
void createBus(QJsonObject bus);
QJsonObject streamBus();
} // namespace Matrix
