#include "stream_effect.h"
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc != 3)
        return 2;
    StreamEffect gain, automatic;
    if (!gain.open("bus_media", "Starting level", false, -23, -6,
                   QString::fromLocal8Bit(argv[1]).toULongLong()) ||
        !automatic.open("bus_media", "Normalized", true, -23, 0,
                        QString::fromLocal8Bit(argv[2]).toULongLong()))
        return 1;
    QTextStream out(stdout), in(stdin);
    QTimer wait;
    QObject::connect(&wait, &QTimer::timeout, &app, [&] {
        if (!gain.alive() || !automatic.alive())
            return app.exit(1);
        if (gain.ready() && automatic.ready()) {
            wait.stop();
            out << gain.sink() << ' ' << automatic.sink() << Qt::endl;
        }
    });
    wait.start(30);
    QSocketNotifier control(0, QSocketNotifier::Read);
    QObject::connect(&control, &QSocketNotifier::activated, &app, [&] {
        const auto cmd = in.readLine();
        if (cmd == "trim")
            automatic.adjust(-6, false);
        if (cmd == "mute")
            gain.adjust(-6, true);
        if (cmd == "quit" || cmd.isNull())
            app.quit();
        else
            out << cmd << ' ' << automatic.correction() << ' ' << automatic.limited() << Qt::endl;
    });
    QTimer::singleShot(30000, &app, &QCoreApplication::quit);
    return app.exec();
}
