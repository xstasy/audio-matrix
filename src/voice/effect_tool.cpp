#include "effect_host.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QSocketNotifier>
#include <QTimer>
#include <cmath>
#include <fcntl.h>
#include <lv2/ui/ui.h>
#include <unistd.h>
#include <X11/Xlib.h>

namespace {
using namespace Effects;
class Editor {
    Description effect;
    QString uid;
    QFile &output;
    QLibrary library;
    Display *display = nullptr;
    Window window = 0;
    Atom closeMessage = 0;
    Urids ids;
    const uint32_t eventTransfer = ids.id(LV2_ATOM__eventTransfer);
    static int onResize(void *handle, int width, int height) {
        auto &editor = *static_cast<Editor *>(handle);
        if (width < 1 || height < 1 || width > 16384 || height > 16384)
            return 1;
        XResizeWindow(editor.display, editor.window, width, height);
        return 0;
    }
    LV2UI_Resize resize{this, onResize};
    LV2_Feature resizeFeature{LV2_UI__resize, &resize}, idleFeature{LV2_UI__idleInterface, nullptr},
        parentFeature{LV2_UI__parent, nullptr};
    const LV2_Feature *features[6]{&ids.mapFeature, &ids.unmapFeature, &parentFeature,
                                   &resizeFeature,  &idleFeature,      nullptr};
    const LV2UI_Descriptor *descriptor = nullptr;
    const LV2UI_Idle_Interface *idle = nullptr;
    LV2UI_Handle handle = nullptr;
    std::unique_ptr<Bridge> bridge;
    QByteArray incoming;
    QJsonObject current;
    // Some editors subscribe to graph data once, at instantiation. Keep these
    // initial messages for a processor that is starting or rejoining a call.
    std::vector<std::pair<unsigned, QByteArray>> subscriptions;
    bool opening = true;
    bool applying = false;
    int reconnect = 0;

    static void write(LV2UI_Controller target, uint32_t i, uint32_t size, uint32_t format, const void *data) {
        auto &self = *static_cast<Editor *>(target);
        if (!data || i >= self.effect.ports.size())
            return;
        const auto &port = self.effect.ports[i];
        if (!port.input)
            return;
        if (format == self.eventTransfer && port.kind == Port::Sequence) {
            if (self.opening && size <= AtomBytes && self.subscriptions.size() < Messages::Capacity)
                self.subscriptions.emplace_back(i, QByteArray(static_cast<const char *>(data), size));
            if (self.bridge->data)
                self.bridge->data->toDsp.push(i, data, size);
            return;
        }
        if (self.applying || format || size != sizeof(float) || port.kind != Port::Control)
            return;
        auto value = *static_cast<const float *>(data);
        if (!std::isfinite(value) || self.current[port.symbol].toDouble(NAN) == value)
            return;
        self.current[port.symbol] = value;
        self.output.write(QJsonDocument(QJsonObject{{port.symbol, value}}).toJson(QJsonDocument::Compact) +
                          '\n');
        self.output.flush();
    }

    void apply(const QJsonObject &params) {
        applying = true;
        for (unsigned i = 0; i < effect.ports.size(); ++i) {
            const auto &port = effect.ports[i];
            if (!port.input || port.kind != Port::Control)
                continue;
            const float value = port.value(params);
            if (current[port.symbol].toDouble(NAN) == value)
                continue;
            current[port.symbol] = value;
            descriptor->port_event(handle, i, sizeof(value), 0, &value);
        }
        applying = false;
    }

    void poll() {
        while (XPending(display)) {
            XEvent event{};
            XNextEvent(display, &event);
            if ((event.type == ClientMessage && Atom(event.xclient.data.l[0]) == closeMessage) ||
                (event.type == DestroyNotify && event.xdestroywindow.window == window)) {
                QCoreApplication::quit();
                return;
            }
            if (event.type == ConfigureNotify && event.xconfigure.window == window) {
                auto *r = static_cast<const LV2UI_Resize *>(descriptor->extension_data(LV2_UI__resize));
                if (r && r->ui_resize)
                    r->ui_resize(handle, event.xconfigure.width, event.xconfigure.height);
            }
        }
        if (++reconnect == 30) {
            if (!bridge->connected()) {
                bridge = std::make_unique<Bridge>(uid, false);
                if (bridge->data)
                    for (const auto &[port, data] : subscriptions)
                        bridge->data->toDsp.push(port, data.constData(), data.size());
            }
            reconnect = 0;
        }
        if (auto *feedback = bridge->data) {
            feedback->lease.store(256, std::memory_order_relaxed);
            for (unsigned i = 0; i < effect.ports.size(); ++i) {
                const auto &p = effect.ports[i];
                if (!p.input && p.kind == Port::Control) {
                    float value = feedback->ports[i].load(std::memory_order_relaxed);
                    if (std::isfinite(value))
                        descriptor->port_event(handle, i, sizeof(value), 0, &value);
                }
            }
            feedback->toEditor.drain([&](unsigned index, const char *data, unsigned bytes) {
                if (index < effect.ports.size() && !effect.ports[index].input &&
                    effect.ports[index].kind == Port::Sequence &&
                    reinterpret_cast<const LV2_Atom *>(data)->size == bytes - sizeof(LV2_Atom))
                    descriptor->port_event(handle, index, bytes, eventTransfer, data);
            });
        }
        if (idle && idle->idle(handle))
            QCoreApplication::quit();
        opening = false;
    }
    void readInput() {
        char block[8192];
        auto size = ::read(STDIN_FILENO, block, sizeof(block));
        if (size <= 0) {
            if (size == 0 || (errno != EAGAIN && errno != EINTR))
                QCoreApplication::quit();
            return;
        }
        incoming.append(block, size);
        while (true) {
            auto end = incoming.indexOf('\n');
            if (end < 0)
                break;
            const auto document = QJsonDocument::fromJson(incoming.left(end));
            incoming.remove(0, end + 1);
            if (document.isObject())
                apply(document.object());
        }
        if (incoming.size() > 2 * 1024 * 1024)
            QCoreApplication::exit(1);
    }

public:
    Editor(const QString &id, const QString &uid, QFile &output)
        : effect(lookup(id)), uid(uid), output(output), library(effect.uiFile),
          bridge(std::make_unique<Bridge>(uid, false)) {}
    ~Editor() {
        if (handle)
            descriptor->cleanup(handle);
        if (display)
            XCloseDisplay(display);
    }
    int run() {
        if (effect.uiFile.isEmpty() || !(display = XOpenDisplay(nullptr)))
            return 1;
        auto get = reinterpret_cast<LV2UI_DescriptorFunction>(library.resolve("lv2ui_descriptor"));
        if (!get)
            return 1;
        for (unsigned i = 0; i < 4096; ++i) {
            auto *candidate = get(i);
            if (!candidate)
                break;
            if (QString::fromUtf8(candidate->URI) == effect.uiUri) {
                descriptor = candidate;
                break;
            }
        }
        if (!descriptor || !descriptor->instantiate || !descriptor->port_event || !descriptor->cleanup ||
            !descriptor->extension_data)
            return 1;
        const auto root = DefaultRootWindow(display);
        window = XCreateSimpleWindow(display, root, 0, 0, 640, 480, 0, 0, 0);
        XStoreName(display, window, ("Audio Matrix - " + effect.name).toUtf8().constData());
        XSelectInput(display, window, StructureNotifyMask);
        closeMessage = XInternAtom(display, "WM_DELETE_WINDOW", False);
        XSetWMProtocols(display, window, &closeMessage, 1);
        XSync(display, False);
        parentFeature.data = reinterpret_cast<void *>(window);
        if (!effect.uiBundle.endsWith('/'))
            effect.uiBundle += '/';
        LV2UI_Widget widget = nullptr;
        handle =
            descriptor->instantiate(descriptor, effect.id.mid(4).toUtf8().constData(),
                                    effect.uiBundle.toUtf8().constData(), write, this, &widget, features);
        if (!handle || !widget)
            return 1;
        const auto child = reinterpret_cast<Window>(widget);
        XWindowAttributes attrs{};
        if (!XGetWindowAttributes(display, child, &attrs))
            return 1;
        XResizeWindow(display, window, attrs.width, attrs.height);
        XMapWindow(display, child);
        XMapRaised(display, window);
        XFlush(display);
        idle = static_cast<const LV2UI_Idle_Interface *>(descriptor->extension_data(LV2_UI__idleInterface));
        QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
        QObject::connect(&input, &QSocketNotifier::activated, [&] { readInput(); });
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&] { poll(); });
        timer.start(20);
        return QCoreApplication::exec();
    }
};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QFile output;
    // Console output from a plugin must not become a parameter update.
    if (!output.open(::dup(STDOUT_FILENO), QIODevice::WriteOnly, QFileDevice::AutoCloseHandle) ||
        ::dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
        return 1;
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--editor") {
        Editor editor(args[2], args[3], output);
        auto result = editor.run();
        if (result)
            qWarning("This LV2 editor needs a compatible X11 or Xwayland display and UI.");
        return result;
    }
    QJsonArray catalog;
    if (args.size() == 2 && args[1] == "--scan")
        catalog = Effects::scan();
    else if (args.size() == 3 && args[1] == "--ladspa")
        catalog = Effects::scanLadspa(args[2]);
    else
        return 1;
    output.write(QJsonDocument(catalog).toJson(QJsonDocument::Compact));
    return output.flush() ? 0 : 1;
}
