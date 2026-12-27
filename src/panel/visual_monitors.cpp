#include "visual_monitors.h"
#include <QGuiApplication>
#include <QMenu>
#include <QPointer>
#include <QScreen>
#ifdef MATRIX_WAYLAND_OUTPUTS
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <deque>
#include <wayland-client.h>
#endif

namespace Viz {
namespace {
QString label(QScreen *screen, QSize pixels) {
    auto name = screen->name();
    if (!pixels.isEmpty())
        name += QString("  ·  %1 × %2").arg(pixels.width()).arg(pixels.height());
    if (screen->refreshRate() > 0)
        name += QString("  ·  %1 Hz").arg(screen->refreshRate(), 0, 'g', 5);
    return name;
}

#ifdef MATRIX_WAYLAND_OUTPUTS
// Wayland can report an integer screen scale of 2 even when mapped windows
// use 1.1. Ask for the current output mode, matched by connector name (v4).
struct Output {
    wl_output *handle;
    QString name;
    QSize pixels;
    bool rotated = false;
};
using Modes = QHash<QString, QSize>;
Modes currentModes() {
    static const wl_output_listener listener{
        [](void *p, wl_output *, int, int, int, int, int, const char *, const char *, int transform) {
            static_cast<Output *>(p)->rotated = transform == WL_OUTPUT_TRANSFORM_90 ||
                transform == WL_OUTPUT_TRANSFORM_270 || transform == WL_OUTPUT_TRANSFORM_FLIPPED_90 ||
                transform == WL_OUTPUT_TRANSFORM_FLIPPED_270;
        },
        [](void *p, wl_output *, uint32_t flags, int w, int h, int) {
            if (flags & WL_OUTPUT_MODE_CURRENT)
                static_cast<Output *>(p)->pixels = QSize(w, h);
        },
        [](void *, wl_output *) {},
        [](void *, wl_output *, int) {},
        [](void *p, wl_output *, const char *name) { static_cast<Output *>(p)->name = QString::fromUtf8(name); },
        [](void *, wl_output *, const char *) {}};
    static const wl_registry_listener globals{
        [](void *p, wl_registry *registry, uint32_t id, const char *interface, uint32_t version) {
            if (version < 4 || qstrcmp(interface, wl_output_interface.name))
                return;
            auto handle = static_cast<wl_output *>(wl_registry_bind(registry, id, &wl_output_interface, 4));
            if (handle) {
                auto &outputs = *static_cast<std::deque<Output> *>(p);
                outputs.push_back({handle, {}, {}});
                wl_output_add_listener(handle, &listener, &outputs.back());
            }
        },
        [](void *, wl_registry *, uint32_t) {}};

    // Use a short-lived connection on a worker so neither round trip can
    // dispatch Qt's events or stall the animation.
    Modes modes;
    auto display = wl_display_connect(nullptr);
    if (!display)
        return modes;
    std::deque<Output> outputs;
    auto registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &globals, &outputs);
    if (wl_display_roundtrip(display) >= 0 && wl_display_roundtrip(display) >= 0)
        for (const auto &out : outputs)
            if (!out.name.isEmpty() && !out.pixels.isEmpty())
                modes.insert(out.name, out.rotated ? out.pixels.transposed() : out.pixels);
    for (const auto &out : outputs)
        wl_output_destroy(out.handle);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return modes;
}
#endif
} // namespace

QMenu *fullscreenMenu(QWidget *parent, std::function<void(QScreen *)> choose) {
    auto menu = new QMenu(parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const bool wayland = QGuiApplication::platformName().startsWith("wayland");
#ifdef MATRIX_WAYLAND_OUTPUTS
    auto modes = wayland ? new QFutureWatcher<Modes>(menu) : nullptr;
#endif
    for (QPointer<QScreen> screen : QGuiApplication::screens()) {
        const QSize size = wayland ? QSize{} : screen->size() * screen->devicePixelRatio();
        auto entry = menu->addAction(label(screen, size));
        QObject::connect(entry, &QAction::triggered, menu, [choose, screen] {
            if (screen)
                choose(screen);
        });
#ifdef MATRIX_WAYLAND_OUTPUTS
        if (modes)
            QObject::connect(modes, &QFutureWatcher<Modes>::finished, entry, [modes, entry, screen] {
                if (screen)
                    entry->setText(label(screen, modes->result().value(screen->name())));
            });
#endif
    }
#ifdef MATRIX_WAYLAND_OUTPUTS
    if (modes)
        modes->setFuture(QtConcurrent::run(currentModes));
#endif
    return menu;
}
} // namespace Viz
