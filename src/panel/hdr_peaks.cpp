// Keep the Qt backing store in sRGB. Illuminated controls use synchronized,
// input-transparent Wayland subsurfaces with a BT.2100 PQ description.
#include "mixer_theme.h"
#include "channel_strip.h"
#include "mixer_widget.h"
#include <QScrollArea>
#include <QScrollBar>
#include "color-management-v1.h"
#include "single-pixel-buffer-v1.h"
#include "viewporter.h"

#include <KScreen/Config>
#include <KScreen/ConfigMonitor>
#include <KScreen/GetConfigOperation>
#include <QApplication>
#include <QPointer>
#include <QScreen>
#include <QWindow>
#include <qpa/qplatformwindow_p.h>
#include <wayland-client.h>
#include <cmath>
#include <cstring>
#include <map>
#include <sys/mman.h>
#include <unistd.h>

namespace {
using NativeWindow = QNativeInterface::Private::QWaylandWindow;

// ST 2084 inverse EOTF, with BT.2020 RGB components in cd/m².
uint32_t pq(double nits) {
    const double y = std::pow(nits / 10000., 2610. / 16384.);
    return uint32_t(
        std::round(UINT32_MAX * std::pow((3424. + 2413. * 32 * y) / (4096. + 2392. * 32 * y), 2523. / 32)));
}

struct PqColor {
    uint32_t red, green, blue;
};

PqColor encodeLight(QColor color, double brightness) {
    const auto linear = [brightness](double x) {
        return brightness * (x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4));
    };
    const double r = linear(color.redF()), g = linear(color.greenF()), b = linear(color.blueF());
    // Transform the Qt sRGB primaries to BT.2020 before applying PQ.
    return {pq(.6274 * r + .3293 * g + .0433 * b), pq(.0691 * r + .9195 * g + .0114 * b),
            pq(.0164 * r + .0880 * g + .8956 * b)};
}

// A column of discrete LED colors with transparent gaps, stretched to the
// width of the rail by the viewport. Only the crop changes during playback.
wl_buffer *railBuffer(wl_shm *shm, const MeterFader &fader) {
    const int height = fader.height();
    QVector<uint32_t> pixels(height, 0);
    for (int row = 0; row < fader.segments(); ++row) {
        const auto c = encodeLight(fader.segmentColor(row), 340);
        const uint32_t rgb = qRgb(c.red >> 24, c.green >> 24, c.blue >> 24);
        const auto segment = fader.segment(0, row);
        std::fill(pixels.begin() + segment.top() + 1, pixels.begin() + segment.bottom(), rgb);
    }
    const int fd = memfd_create("matrix-leds", MFD_CLOEXEC);
    if (fd < 0)
        return nullptr;
    const int bytes = height * int(sizeof(uint32_t));
    if (write(fd, pixels.constData(), bytes) != bytes) {
        close(fd);
        return nullptr;
    }
    auto pool = wl_shm_create_pool(shm, fd, bytes);
    close(fd);
    auto buffer = wl_shm_pool_create_buffer(pool, 0, 1, height, 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    return buffer;
}

enum LightId { LeftRail, RightRail, LeftPeak, RightPeak, FaderLine, Button };

struct Light {
    wl_surface *surface = nullptr;
    wl_subsurface *sub = nullptr;
    wp_viewport *viewport = nullptr;
    wp_color_management_surface_v1 *color = nullptr;
    QRect rect;
    QColor colorValue;
    wl_buffer *buffer = nullptr;
    int railHeight = 0;
    int cropY = 0;

    Light() = default;
    Light(const Light &) = delete;
    Light &operator=(const Light &) = delete;
    ~Light() {
        wp_color_management_surface_v1_destroy(color);
        wp_viewport_destroy(viewport);
        wl_subsurface_destroy(sub);
        wl_surface_destroy(surface);
        if (buffer)
            wl_buffer_destroy(buffer);
    }
};

class HdrLights final : public QObject {
  public:
    HdrLights(QWidget *mixer, NativeWindow *native, QNativeInterface::QWaylandApplication *wayland)
        : QObject(mixer), mixer(mixer), native(native), compositor(wayland->compositor()) {
        auto watch = [this,mixer] {
            lights.clear();
            for (auto frame : mixer->findChildren<QFrame *>("strip")) {
                auto strip = static_cast<ChannelStrip *>(frame);
                strip->fader->installEventFilter(this);
                for (auto button : strip->findChildren<QPushButton *>())
                    if (button->isCheckable())
                        button->installEventFilter(this);
            }
        };
        watch();
        if (auto *owner = qobject_cast<MixerWidget *>(mixer))
            connect(owner, &MixerWidget::layoutChanged, this, watch);
        if (auto *area = mixer->findChild<QScrollArea *>())
            connect(area->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this, area] {
                lights.clear();
                area->widget()->update();
            });
        connect(native, &NativeWindow::surfaceDestroyed, this, [this] { lights.clear(); });
        connect(mixer->window()->windowHandle(), &QWindow::screenChanged, this, &HdrLights::checkScreen);
        static const wl_registry_listener listener = {
            [](void *ctx, wl_registry *reg, uint32_t id, const char *name, uint32_t) {
                static_cast<HdrLights *>(ctx)->bind(reg, id, name);
            },
            [](void *, wl_registry *, uint32_t) {}};
        registry = wl_display_get_registry(wayland->display());
        wl_registry_add_listener(registry, &listener, this);
    }

    ~HdrLights() override {
        lights.clear();
        if (description)
            wp_image_description_v1_destroy(description);
        if (manager)
            wp_color_manager_v1_destroy(manager);
        if (shm)
            wl_shm_destroy(shm);
        if (pixel)
            wp_single_pixel_buffer_manager_v1_destroy(pixel);
        if (viewporter)
            wp_viewporter_destroy(viewporter);
        if (subcompositor)
            wl_subcompositor_destroy(subcompositor);
        wl_registry_destroy(registry);
    }

  private:
    void bind(wl_registry *reg, uint32_t id, const char *name) {
        // Use version 1 throughout, including the original description ready event.
        auto get = [reg, id, name](auto &ptr, const wl_interface &type) {
            if (!ptr && !std::strcmp(name, type.name)) {
                ptr = static_cast<std::decay_t<decltype(ptr)>>(wl_registry_bind(reg, id, &type, 1));
                return true;
            }
            return false;
        };
        get(subcompositor, wl_subcompositor_interface);
        get(shm, wl_shm_interface);
        get(viewporter, wp_viewporter_interface);
        get(pixel, wp_single_pixel_buffer_manager_v1_interface);
        if (!get(manager, wp_color_manager_v1_interface))
            return;
        static const wp_color_manager_v1_listener features = {
            [](void *, auto *, uint32_t) {},
            [](void *ctx, auto *, uint32_t f) {
                if (f == WP_COLOR_MANAGER_V1_FEATURE_PARAMETRIC)
                    static_cast<HdrLights *>(ctx)->parametric = true;
            },
            [](void *ctx, auto *, uint32_t f) {
                if (f == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ)
                    static_cast<HdrLights *>(ctx)->hasPq = true;
            },
            [](void *ctx, auto *, uint32_t p) {
                if (p == WP_COLOR_MANAGER_V1_PRIMARIES_BT2020)
                    static_cast<HdrLights *>(ctx)->bt2020 = true;
            },
            [](void *ctx, auto *) { static_cast<HdrLights *>(ctx)->createDescription(); }};
        wp_color_manager_v1_add_listener(manager, &features, this);
    }

    void createDescription() {
        if (!pixel || !viewporter || !subcompositor || !parametric || !hasPq || !bt2020)
            return;
        auto params = wp_color_manager_v1_create_parametric_creator(manager);
        wp_image_description_creator_params_v1_set_tf_named(
            params, WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ);
        wp_image_description_creator_params_v1_set_primaries_named(params,
                                                                   WP_COLOR_MANAGER_V1_PRIMARIES_BT2020);
        description = wp_image_description_creator_params_v1_create(params);
        static const wp_image_description_v1_listener listener = {
            [](void *, auto *, uint32_t, const char *) {},
            [](void *ctx, auto *, uint32_t) { static_cast<HdrLights *>(ctx)->watchDisplays(); }};
        wp_image_description_v1_add_listener(description, &listener, this);
    }

    void watchDisplays() {
        auto op = new KScreen::GetConfigOperation(KScreen::ConfigOperation::NoEDID, this);
        connect(op, &KScreen::ConfigOperation::finished, this, [this](KScreen::ConfigOperation *result) {
            if (result->hasError() || !result->config())
                return;
            config = result->config();
            auto monitor = KScreen::ConfigMonitor::instance();
            monitor->addConfig(config);
            connect(monitor, &KScreen::ConfigMonitor::configurationChanged, this, &HdrLights::checkScreen);
            checkScreen();
        });
    }

    void checkScreen() {
        bool hdr = false;
        if (config && mixer->screen()) {
            const auto outputs = config->outputs();
            for (const auto &out : outputs)
                if (out->name() == mixer->screen()->name() && out->isEnabled())
                    hdr = out->isHdrEnabled();
        }
        if (hdr == enabled)
            return;
        enabled = hdr;
        lights.clear();
        mixer->update();
    }

    bool eventFilter(QObject *obj, QEvent *event) override {
        if (!enabled)
            return false;
        auto widget = static_cast<QWidget *>(obj);
        if (event->type() == QEvent::Hide) {
            std::erase_if(lights, [widget](const auto &entry) { return entry.first.first == widget; });
        } else if (event->type() == QEvent::Paint && widget->isVisible() && native && native->surface()) {
            if (theme != &mixerTheme()) {
                // Surface damage only covers the visible crop. Start each rail on a fresh
                // surface so rising levels cannot reveal cached pixels from the old theme.
                std::erase_if(lights, [](const auto &entry) { return entry.second.railHeight != 0; });
                theme = &mixerTheme();
            }
            if (auto button = qobject_cast<QPushButton *>(widget)) {
                QRect rect = button->isEnabled() ? ChannelStrip::statusLight(button) : QRect();
                show(widget, Button, rect, button->isChecked() ? mixerTheme().muted : mixerTheme().accent);
            } else {
                auto fader = static_cast<MeterFader *>(widget);
                if (shm) {
                    show(fader, LeftRail, fader->litRail(0), {}, fader);
                    show(fader, RightRail, fader->litRail(1), {}, fader);
                }
                show(fader, LeftPeak, fader->peakMark(0), mixerTheme().peak);
                show(fader, RightPeak, fader->peakMark(1), mixerTheme().peak);
                show(fader, FaderLine, fader->isEnabled() ? fader->capLight() : QRect(),
                     mixerTheme().accent);
            }
        }
        return false;
    }

    void show(QWidget *widget, LightId id, QRect r, QColor color, const MeterFader *rail = nullptr) {
        const auto key = std::make_pair(widget, id);
        if (r.isEmpty() || !widget->visibleRegion().contains(r)) {
            lights.erase(key);
            return;
        }
        const int cropY = rail ? r.top() : 0;
        const int railHeight = rail ? rail->height() : 0;
        r.adjust(1, rail ? 0 : 1, -1, rail ? 0 : -1);
        r.translate(widget->mapTo(widget->window(), QPoint()));
        auto &light = lights[key];
        const bool redraw = !light.buffer || light.colorValue != color || light.railHeight != railHeight;
        if (!redraw && light.rect == r && light.cropY == cropY)
            return;
        if (!light.surface) {
            light.surface = wl_compositor_create_surface(compositor);
            auto input = wl_compositor_create_region(compositor);
            wl_surface_set_input_region(light.surface, input);
            wl_region_destroy(input);
            light.sub = wl_subcompositor_get_subsurface(subcompositor, light.surface, native->surface());
            light.viewport = wp_viewporter_get_viewport(viewporter, light.surface);
            light.color = wp_color_manager_v1_get_surface(manager, light.surface);
            wp_color_management_surface_v1_set_image_description(
                light.color, description, WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL);
        }
        if (rail) {
            // A new signal can arrive while a red peak is still decaying.
            auto peak = lights.find({widget, id == LeftRail ? LeftPeak : RightPeak});
            if (light.rect.isEmpty() && peak != lights.end())
                wl_subsurface_place_above(peak->second.sub, light.surface);
            wp_viewport_set_source(light.viewport, 0, wl_fixed_from_int(cropY), wl_fixed_from_int(1),
                                   wl_fixed_from_int(r.height()));
        }
        wp_viewport_set_destination(light.viewport, r.width(), r.height());
        wl_subsurface_set_position(light.sub, r.x(), r.y());
        wl_buffer *buffer = nullptr;
        if (rail && redraw) {
            buffer = railBuffer(shm, *rail);
            if (!buffer) {
                lights.erase(key);
                return;
            }
        } else if (!rail && redraw) {
            const auto c = encodeLight(color, 480);
            buffer = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(pixel, c.red, c.green, c.blue,
                                                                              UINT32_MAX);
        }
        if (buffer) {
            wl_surface_attach(light.surface, buffer, 0, 0);
            if (wl_surface_get_version(light.surface) >= WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION)
                wl_surface_damage_buffer(light.surface, 0, 0, 1, rail ? railHeight : 1);
            else
                wl_surface_damage(light.surface, 0, 0, r.width(), r.height());
        }
        wl_surface_commit(light.surface);
        if (buffer) {
            if (light.buffer)
                wl_buffer_destroy(light.buffer);
            light.buffer = buffer;
        }
        light.railHeight = railHeight;
        light.cropY = cropY;
        light.rect = r;
        light.colorValue = color;
    }

    QWidget *mixer;
    QPointer<NativeWindow> native;
    wl_compositor *compositor;
    wl_registry *registry;
    wl_subcompositor *subcompositor = nullptr;
    wl_shm *shm = nullptr;
    wp_viewporter *viewporter = nullptr;
    wp_single_pixel_buffer_manager_v1 *pixel = nullptr;
    wp_color_manager_v1 *manager = nullptr;
    wp_image_description_v1 *description = nullptr;
    bool parametric = false, hasPq = false, bt2020 = false, enabled = false;
    const MixerTheme *theme = nullptr;
    KScreen::ConfigPtr config;
    std::map<std::pair<QWidget *, LightId>, Light> lights;
};
} // namespace

void enableHdrLights(QWidget *mixer) {
    if (qEnvironmentVariableIntValue("MATRIX_DISABLE_HDR"))
        return;
    auto wayland = qApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    auto native = mixer->window()->windowHandle()->nativeInterface<NativeWindow>();
    if (wayland && native)
        new HdrLights(mixer, native, wayland);
}
