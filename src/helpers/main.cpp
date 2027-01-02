#include "formats.h"
#include "live_graph.h"
#include "common.h"
#include "devices.h"
#include "nodes.h"
#include "headset.h"

#include <QCoreApplication>
#include <QTextStream>

namespace Matrix {
int recoveryCommand(const QStringList &args);
int makeConfigCommand(const QStringList &args);
int prepareGraphCommand(const QStringList &args);
int setupServicesCommand(const QStringList &args);
int restartUpdatedAudioCommand(const QStringList &args);
int installDesktopCommand(const QStringList &args);
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    auto args = app.arguments();
    args.removeFirst();
    const auto command = args.isEmpty() ? QString{} : args.takeFirst();

    using namespace Matrix;
    try {
        if (command == QStringLiteral("headset")) return headsetCommand(args);
        if (command == QStringLiteral("graph-service")) return graphServiceCommand(args);
        if (command == QStringLiteral("layout-apply")) return layoutApplyCommand(args);
        if (command == QStringLiteral("formats")) return formatsCommand(args);
        if (command == QStringLiteral("outputs")) return outputCommand(args);
        if (command == QStringLiteral("microphones")) return microphoneCommand(args);
        if (command == QStringLiteral("nodes")) return watchNodes(args);
        if (command == QStringLiteral("defaults")) return defaultsCommand(args);
        if (command == QStringLiteral("recovery")) return recoveryCommand(args);
        if (command == QStringLiteral("make-config")) return makeConfigCommand(args);
        if (command == QStringLiteral("prepare-graph")) return prepareGraphCommand(args);
        if (command == QStringLiteral("setup-services")) return setupServicesCommand(args);
        if (command == QStringLiteral("restart-updated-audio")) return restartUpdatedAudioCommand(args);
        if (command == QStringLiteral("install-desktop")) return installDesktopCommand(args);
        throw Error(QStringLiteral("Unknown Audio Matrix helper command: %1").arg(command));
    } catch (const std::exception &error) {
        QTextStream(stderr) << QString::fromUtf8(error.what()) << '\n';
        return 1;
    }
}
