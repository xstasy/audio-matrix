#include "visual_canvas.h"
#include "visual_pool.h"
#include "visual_track_motion.h"
#ifdef MATRIX_GOLD_RIVERS
#include "gold_rivers.h"
#endif
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QQuickItem>
#include <QQuickWindow>
#ifdef MATRIX_VISUAL_DIRECT_TICK
#include <QtQuickWidgets/private/qquickwidget_p.h>
#endif
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGMaterial>
#include <QSGTexture>
#include <QSGTransformNode>
#include <QTimeZone>
#include <QVulkanInstance>
#include <QVulkanFunctions>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

namespace Viz {
namespace {
// std140 layout shared by canvas.vert and header.glsl. No live audio is read
// from the render callback. A node receives one snapshot during Qt Quick sync.
struct Uniforms {
    float matrix[16]{};
    QVector4D viewport, audio, base, scene;
    float controls[maxControls]{};
    QVector4D clock, peaks, waveform[128];
};
static_assert(sizeof(Uniforms) == (16 + 16 + maxControls + 8 + 512) * sizeof(float));

// Keep the measured channels in R/G. B carries a separate response for
// artistic effects. Spread narrow peaks over nearby pitches so even a scene
// with only a handful of rings can pick up a note between two of them.
QImage spectrumImage(const Frame &frame, float sensitivity) {
    const int n = frame.bands;
    QImage image(n, 1, QImage::Format_RGBX8888);
    auto *pixels = image.bits();
    const auto encode = [sensitivity](float value) { return qRound(255 * qBound(0.f, value * sensitivity, 1.f)); };
    // Two passes with a half-width of about one semitone on the log axis.
    const float falloff = std::exp2(-120.f / (n - 1));
    float peak = 0;
    for (int i = 0; i < n; ++i) {
        const float v = qMax(frame.left[i], frame.right[i]);
        const float accent = qMin(.35f, 2.5f * frame.rise[i]);
        peak = qMax(peak * falloff, qMin(1.f, .92f * v + accent));
        pixels[4*i] = encode(frame.left[i]);
        pixels[4*i+1] = encode(frame.right[i]);
        pixels[4*i+2] = encode(peak);
        pixels[4*i+3] = 255;
    }
    peak = 0;
    for (int i = n - 1; i >= 0; --i) {
        auto &response = pixels[4*i+2];
        peak = qMax(peak * falloff, float(response));
        response = qRound(peak);
    }
    return image;
}

struct ImageBinding {
    std::unique_ptr<QSGTexture> texture;
    qint64 key = 0;
    void sync(QQuickWindow *window, const QImage &image) {
        if (key == image.cacheKey())
            return;
        texture.reset(window->createTextureFromImage(image));
        if (texture)
            texture->setFiltering(QSGTexture::Linear);
        key = image.cacheKey();
    }
};

struct Material : QSGMaterial {
    QString group;
    Uniforms uniforms;
    ImageBinding mask, spectrum;

    explicit Material(const QString &name) : group(name) {
        setFlag(NoBatching);
        setFlag(RequiresFullMatrix);
    }
    QSGMaterialType *type() const override {
        // Each group has a different fragment shader. Qt caches by this key.
        static std::map<QString, QSGMaterialType> types = [] {
            std::map<QString, QSGMaterialType> result;
            for (const auto &v : catalog())
                result.try_emplace(v.group);
            return result;
        }();
        return &types.at(group);
    }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override;
};

class Shader final : public QSGMaterialShader {
  public:
    explicit Shader(const QString &group) {
        setShaderFileName(VertexStage, ":/visuals/canvas.vert.qsb");
        setShaderFileName(FragmentStage, ":/visuals/" + group + ".frag.qsb");
    }
    bool updateUniformData(RenderState &state, QSGMaterial *next, QSGMaterial *) override {
        auto &values = static_cast<Material *>(next)->uniforms;
        const auto matrix = state.combinedMatrix();
        std::memcpy(values.matrix, matrix.constData(), sizeof(values.matrix));
        values.viewport.setX(state.opacity());
        auto buf = state.uniformData();
        if (buf->size() < qsizetype(sizeof(values)))
            return false;
        std::memcpy(buf->data(), &values, sizeof(values));
        return true;
    }
    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture, QSGMaterial *next,
                            QSGMaterial *) override {
        if (binding != 1 && binding != 2)
            return;
        auto material = static_cast<Material *>(next);
        *texture = (binding == 1 ? material->mask : material->spectrum).texture.get();
        if (*texture)
            (*texture)->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    }
};
QSGMaterialShader *Material::createShader(QSGRendererInterface::RenderMode) const {
    return new Shader(group);
}

QImage textMask(const QString &text) {
    QImage image(text.isEmpty() ? QSize(1, 1) : QSize(1024, 256), QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::transparent);
    if (text.isEmpty())
        return image;
    QPainter painter(&image);
    QFont font("Noto Sans");
    font.setWeight(QFont::Black);
    font.setPixelSize(190);
    painter.setFont(font);
    const QRectF box = QFontMetricsF(font).tightBoundingRect(text);
    const qreal scale = std::min(982. / qMax(1., box.width()), 220. / qMax(1., box.height()));
    painter.translate(512, 128);
    painter.scale(scale, scale);
    painter.setPen(Qt::white);
    painter.drawText(-box.center(), text);
    return image;
}
QString clockLabel(QDateTime when, int display, bool seconds) {
    QTime clock = when.time();
    if (display == 2)
        return when.date().toString("yy:MM:dd");
    if (display == 1)
        clock = QTime((clock.hour() + 11) % 12 + 1, clock.minute(), clock.second());
    if (display == 3)
        clock = QTime(0, 0).addSecs(-QTime(0, 0).secsTo(clock));
    return clock.toString(seconds ? "HH:mm:ss" : "HH:mm");
}

// Keep both faces of a split flap in one texture. The shader can turn a
// single leaf at a time, even across midnight and time zone transitions.
QImage flipMask(const QString &previous, const QString &current) {
    auto image = textMask(current);
    const auto old = textMask(previous);
    for (int y = 0; y < image.height(); ++y) {
        auto *dst = image.scanLine(y);
        const auto *src = old.constScanLine(y);
        for (int x = 0; x < image.width() * 4; x += 4) {
            dst[x] = src[x + 3];
            dst[x + 1] = dst[x + 3];
            dst[x + 2] = 0;
            dst[x + 3] = 255;
        }
    }
    return image;
}

// Supersample each lane once for its current track, size and visual color.
// The cover-facing edge is the pivot, so the two lines always move together.
constexpr int titleScale = 4;
QImage titleImage(const QString &text, QSize area, bool right, const QColor &tint) {
    const auto lines = text.split('\n', Qt::SkipEmptyParts).mid(0, 2);
    const qreal outline = qBound(1., area.height() / 120., 2.);
    const int padding = qCeil(4 * outline);
    const int maxWidth = qBound(1, area.width() - 2 * padding - 8, 1000) * titleScale;
    int titlePixels = qBound(16, qRound(area.height() * .25), 64) * titleScale;
    // Fit borderline titles before eliding, keeping both lines proportional.
    QFont titleFont("Noto Sans");
    titleFont.setWeight(QFont::Bold);
    titleFont.setPixelSize(titlePixels);
    const int natural = QFontMetrics(titleFont).horizontalAdvance(lines.value(lines.size() - 1));
    if (natural > maxWidth)
        titlePixels = qMax(qMax(16 * titleScale, qRound(titlePixels * .84)), titlePixels * maxWidth / natural);
    struct Line {
        QFont font;
        QString text;
        int width, baseline;
    };
    std::array<Line, 2> rows;
    int width = 1, height = 0;
    for (int i = 0; i < lines.size(); ++i) {
        auto &row = rows[i];
        const bool artist = i == 0 && lines.size() == 2;
        row.font = titleFont;
        row.font.setPixelSize(artist ? qRound(titlePixels * .8) : titlePixels);
        row.font.setWeight(artist ? QFont::DemiBold : QFont::Bold);
        const QFontMetrics metrics(row.font);
        row.text = metrics.elidedText(lines.at(i), Qt::ElideRight, maxWidth);
        row.width = metrics.horizontalAdvance(row.text);
        row.baseline = height + metrics.ascent();
        height += metrics.height();
        width = qMax(width, row.width);
    }
    const int pad = padding * titleScale;
    QImage image(width + 2 * pad, height + 2 * pad, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto accent = QColor::fromRgbF(.6f + .4f * tint.redF(), .6f + .4f * tint.greenF(),
                                         .6f + .4f * tint.blueF());
    for (int i = 0; i < lines.size(); ++i) {
        const auto &row = rows[i];
        const QPointF baseline(pad + (right ? width - row.width : 0), pad + row.baseline);
        QPainterPath path;
        path.addText(baseline, row.font, row.text);
        painter.strokePath(path, QPen(QColor(0, 0, 0, 76), 6 * titleScale * outline, Qt::SolidLine,
                                      Qt::RoundCap, Qt::RoundJoin));
        painter.strokePath(path, QPen(QColor(0, 0, 0, 224), 2.5 * titleScale * outline, Qt::SolidLine,
                                      Qt::RoundCap, Qt::RoundJoin));
        painter.setFont(row.font);
        painter.setPen(i == 0 && lines.size() == 2 ? accent : QColor(Qt::white));
        painter.drawText(baseline, row.text);
    }
    return image;
}

struct TitleNode final : QSGTransformNode {
    qint64 key;
    TitleNode(QQuickWindow *window, QSGTexture *texture, const QImage &image, bool right)
        : key(image.cacheKey()) {
        auto label = window->createImageNode();
        label->setTexture(texture);
        label->setOwnsTexture(true);
        label->setFiltering(QSGTexture::Linear);
        label->setMipmapFiltering(QSGTexture::Linear);
        const QSizeF size = QSizeF(image.size()) / titleScale;
        label->setRect(right ? -size.width() : 0, -size.height() * .5, size.width(), size.height());
        appendChildNode(label);
    }
};

// Clip in canvas coordinates, outside the animated transform. The title
// never enters the sleeve or the rest of the scene, even in narrow windows.
class FlyingTitle final : public QQuickItem {
    QString text;
    QImage image;
    QColor tint;
    bool right;
    float time = 0, level = 0, beat = 0;

  public:
    FlyingTitle(QQuickItem *parent, bool rightSide) : QQuickItem(parent), right(rightSide) {
        setFlag(ItemHasContents);
        setClip(true);
        setZ(1); // Both track lanes stay above the temporary outgoing scene.
    }

    void place(const QString &title, const QRectF &area, const Uniforms &u) {
        setPosition(area.topLeft());
        if (size() != area.size() || text != title) {
            setSize(area.size());
            text = title;
            image = {};
            sync(u);
        }
    }

    void sync(const Uniforms &u) {
        time = u.viewport.y();
        level = u.audio.x();
        beat = u.base.w();
        const auto color = QColor::fromRgbF(u.base.x(), u.base.y(), u.base.z());
        if (image.isNull() || tint != color) {
            tint = color;
            image = titleImage(text, size().toSize(), right, tint);
        }
        update();
    }

    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto node = static_cast<TitleNode *>(old);
        if (!node || node->key != image.cacheKey()) {
            delete node;
            auto texture = window()->createTextureFromImage(image, QQuickWindow::TextureHasMipmaps);
            if (!texture)
                return nullptr;
            node = new TitleNode(window(), texture, image, right);
        }
        // A shallow approach and retreat replaces the full-frame fly-through.
        const auto [phase, depth, lift, sway] = TrackMotion(time, beat, right);
        const float approach = .85f + .11f * depth + .025f * level + .015f * beat;
        const float inset = 2.5f + 1.5f * depth + .8f * std::sin(phase * .72f);
        const float tilt = qMin(2.1f, float(6.5 * height() / width())) * sway;
        QMatrix4x4 pose;
        pose.translate(right ? width() - inset : inset, height() * .5 + 1.5f - lift);
        pose.rotate(right ? -tilt : tilt, 0, 0, 1);
        pose.scale(approach, approach * (.98f + .02f * std::cos(phase * .76f)));
        node->setMatrix(pose);
        return node;
    }
};
} // namespace

class SceneItem : public QQuickItem {
  public:
    QString group, lettering;
    bool usingHistory = false;
    const bool fading;
    std::array<FlyingTitle *, 2> flights{};
    Uniforms uniforms;
    QImage mask = textMask({}), spectrum;
#ifdef MATRIX_GOLD_RIVERS
    GoldItem *gold = nullptr;

    void takeGold(SceneItem *source) {
        delete gold;
        gold = nullptr;
        if (source->gold) {
            gold = new GoldItem(this);
            gold->transferFrom(source->gold);
            delete std::exchange(source->gold, nullptr);
        }
    }
#endif
    explicit SceneItem(SceneItem *parent = nullptr) : QQuickItem(parent), fading(parent != nullptr) {
        setFlag(ItemHasContents);
    }

    void present(History *history, const Visual &visual, const Look &look, const Frame &frame, float time, qreal scale);

    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto *node = static_cast<QSGGeometryNode *>(old);
#ifdef MATRIX_GOLD_RIVERS
        if (gold) {
            delete node;
            return nullptr;
        }
#endif
        if (group.isEmpty() || width() < 1 || height() < 1) {
            delete node;
            return nullptr;
        }
        if (node && static_cast<Material *>(node->material())->group != group) {
            delete node;
            node = nullptr;
        }
        if (!node) {
            node = new QSGGeometryNode;
            node->setGeometry(new QSGGeometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4));
            node->setFlag(QSGNode::OwnsGeometry);
            auto material = new Material(group);
            material->setFlag(QSGMaterial::Blending, fading);
            node->setMaterial(material);
            node->setFlag(QSGNode::OwnsMaterial);
        }
        auto material = static_cast<Material *>(node->material());
        material->mask.sync(window(), mask);
        material->spectrum.sync(window(), spectrum);
        material->uniforms = uniforms;
        QSGGeometry::updateTexturedRectGeometry(node->geometry(), boundingRect(), QRectF(0, 0, 1, 1));
        node->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        return node;
    }
};

class FadingScene final : public SceneItem {
  public:
    // This state can follow the visual to another window. Scene graph nodes
    // and textures always belong to their original Qt Quick window.
    struct State {
        Visual visual;
        Look look;
        History history;
        float startTime;
        int durationMs;
        QElapsedTimer clock;
    } state;

    FadingScene(SceneItem *parent, State previous) : SceneItem(parent), state(std::move(previous)) {}
};

void Canvas::configureGraphics() {
    // Respect explicit Qt overrides and the offscreen test backend.
    if (qEnvironmentVariableIsSet("QSG_RHI_BACKEND") || qEnvironmentVariableIsSet("QT_QUICK_BACKEND"))
        return;
    const auto platform = QGuiApplication::platformName();
#if QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
    // Qt 6.4 can reuse a Vulkan swapchain after Wayland has destroyed its
    // surface when switching between fullscreen, detached and docked views.
    if (platform.startsWith("wayland")) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
        return;
    }
#endif
    if (platform.startsWith("wayland") || platform == "xcb") {
        QVulkanInstance probe;
        if (probe.create()) {
            uint32_t devices = 0;
            if (probe.functions()->vkEnumeratePhysicalDevices(probe.vkInstance(), &devices, nullptr) ==
                    VK_SUCCESS &&
                devices)
                QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
        }
    }
}

Canvas::Canvas(QWidget *parent, History *session)
    : QQuickWidget(parent), scene(new SceneItem), history(session ? session : &local) {
    setClearColor(QColor("#050611"));
    setResizeMode(SizeRootObjectToView);
    // Adding the page to a tab can replace Qt 6.4's internal Quick window.
    // Let QQuickWidget retain and reattach the scene as its root item.
    setContent(QUrl(), nullptr, scene);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void Canvas::setFlyingTitle(int lane, const QString &text, const QRectF &area) {
    if (lane < 0 || lane >= int(scene->flights.size()))
        return;
    auto &flight = scene->flights[lane];
    if (text.isEmpty() || area.isEmpty()) {
        delete flight;
        flight = nullptr;
        return;
    }
    if (!flight)
        flight = new FlyingTitle(scene, lane == 1);
    flight->place(text, area, scene->uniforms);
}

void Canvas::beginTransition(int durationMs, const Visual &from, const Look &look) {
    finishTransition();
    if (durationMs <= 0 || scene->group.isEmpty())
        return;
    outgoing = new FadingScene(scene, {from, look, *history, scene->uniforms.viewport.y(), durationMs, {}});
#ifdef MATRIX_GOLD_RIVERS
    if (scene->gold) {
        outgoing->gold = std::exchange(scene->gold, nullptr);
        outgoing->gold->setParent(outgoing);
        outgoing->gold->setParentItem(outgoing);
    }
#endif
    outgoing->state.clock.start();
}

bool Canvas::goldSupported() const {
#ifdef MATRIX_GOLD_RIVERS
    return GoldItem::supported(quickWindow()->rhi()) && (!scene->gold || !scene->gold->failed());
#else
    return false;
#endif
}

QSize Canvas::goldOutputSize() const {
#ifdef MATRIX_GOLD_RIVERS
    if (scene->gold)
        return scene->gold->effectiveColorBufferSize();
#endif
    return {};
}

QSize Canvas::goldFieldSize() const {
#ifdef MATRIX_GOLD_RIVERS
    if (scene->gold)
        return scene->gold->fieldSize();
#endif
    return {};
}

void Canvas::takeTransitionFrom(Canvas *source) {
    if (!source || source == this)
        return;
    finishTransition();
#ifdef MATRIX_GOLD_RIVERS
    scene->takeGold(source->scene);
#endif
    if (source->outgoing) {
        outgoing = new FadingScene(scene, std::move(source->outgoing->state));
#ifdef MATRIX_GOLD_RIVERS
        outgoing->takeGold(source->outgoing);
#endif
        source->finishTransition();
    }
}

void Canvas::finishTransition() {
    delete outgoing;
    outgoing = nullptr;
}

void SceneItem::present(History *history, const Visual &visual, const Look &look, const Frame &frame, float time,
                        qreal scale) {
    auto &u = uniforms;
    u.viewport = QVector4D(1, time, width() * scale, height() * scale);
    const auto amplify = [&](float value) { return std::clamp(value * look.sensitivity, -1.f, 1.f); };
    u.audio = QVector4D(amplify(frame.level), amplify(frame.bass), amplify(frame.mid), amplify(frame.high));
    u.peaks = QVector4D(amplify(frame.peakL), amplify(frame.peakR), 0, 0);
    u.base = QVector4D(look.color.redF(), look.color.greenF(), look.color.blueF(), amplify(frame.beat));
    u.scene = QVector4D(visual.index, look.zoom, look.brightness, qMax(0.f, look.color.hsvHueF()));
    for (int i = 0; i < maxControls; ++i)
        u.controls[i] = i < visual.controls.size() ? visual.modulated(i, look, frame) : 0.f;
    for (size_t i = 0; i < frame.waveL.size(); ++i)
        u.waveform[i / 4][i % 4] = amplify(.5f * (frame.waveL[i] + frame.waveR[i]));
    auto nextSpectrum = spectrumImage(frame, look.sensitivity);
    if (nextSpectrum != spectrum)
        spectrum = std::move(nextSpectrum);
    if (visual.name == "Peak Meter" || visual.name == "VU Meter") {
        const auto ms = QDateTime::currentMSecsSinceEpoch();
        u.peaks.setZ(history->left.held(u.peaks.x(), u.controls[4], u.controls[5], ms));
        u.peaks.setW(history->right.held(u.peaks.y(), u.controls[4], u.controls[5], ms));
    } else {
        history->left = {};
        history->right = {};
    }
    QString text = look.text, previous;
    if (visual.group == "time") {
        const QTimeZone zone(look.zone.toUtf8());
        const auto now =
            zone.isValid() ? QDateTime::currentDateTimeUtc().toTimeZone(zone) : QDateTime::currentDateTime();
        const auto clock = now.time();
        u.clock = QVector4D(clock.hour(), clock.minute(), clock.second(), clock.msec() * .001f);
        if (!visual.controls.isEmpty() && visual.controls.last().name == "Display") {
            const int display = qRound(u.controls[visual.controls.size() - 1]);
            const bool seconds = u.controls[0] >= .5f;
            text = clockLabel(now, display, seconds);
            if (visual.name == "Flip Clock")
                previous =
                    clockLabel(display == 2 ? now.addDays(-1) : now.addSecs(seconds ? -1 : -60), display, seconds);
        }
    }
    if (visual.name == "Scrolling Text" || visual.name == "DVD Screensaver")
        text = expandClockTokens(text, QDateTime::currentDateTime());
    const bool timeline = visual.name == "Timeline";
    const bool scope = visual.name == "Oscilloscope" || visual.name == "Oscilloscope Glow";
    if (timeline || scope || visual.name == "Waterfall" || visual.name == "Pitch Stream" ||
        visual.name == "Piano Fall" || visual.name == "Background Discs" || visual.name == "Spectra Bars" ||
        visual.name == "Spectrum Analyzer" || visual.name == "Spectrum") {
        const auto ms = QDateTime::currentMSecsSinceEpoch();
        if (timeline)
            history->timeline(u.audio.x(), u.peaks.x(), u.peaks.y(), u.controls[0], ms);
        else if (visual.name == "Spectra Bars")
            history->push(poolBars(spectrum, qRound(u.controls[0])), ms, nullptr, 1.f, true);
        else if (visual.name == "Pitch Stream") {
            // Old columns remain meaningful during audio modulation of the
            // range. Start fresh when the user edits the range itself.
            const std::array<float, 2> range{look.values[1], look.values[2]};
            if (range != history->pitchRange) {
                history->clear();
                history->pitchRange = range;
            }
            history->push(poolPitch(spectrum, u.controls[1], u.controls[2]), ms);
        } else
            history->push(spectrum, ms, scope ? &frame : nullptr, look.sensitivity);
        mask = history->image;
        usingHistory = true;
    } else {
        const QString key = previous + QChar(0) + text;
        if (usingHistory || key != lettering)
            mask = previous.isEmpty() ? textMask(text) : flipMask(previous, text);
        history->clear();
        usingHistory = false;
        lettering = key;
    }
    group = visual.group;
#ifdef MATRIX_GOLD_RIVERS
    if (visual.name == "Gold Rivers") {
        if (!gold)
            gold = new GoldItem(this);
        GoldFrame next;
        next.clock.setX(time);
        if (look.musicReactions) {
            next.audio = u.audio;
            next.pulse = QVector4D(u.base.w(), 0, u.peaks.x(), u.peaks.y());
        }
        next.view = QVector4D(qMax(1.f, u.viewport.z()) / qMax(1.f, u.viewport.w()), look.zoom,
                              look.brightness, 0);
        next.tint = u.base;
        const auto pigment = [](QColor c) { return QVector4D(c.redF(), c.greenF(), c.blueF(), 1); };
        next.second = pigment(look.second);
        next.third = pigment(look.third);
        next.material.setX(look.marbling);
        next.material.setW(look.cameraTravel);
        next.lens = QVector4D(look.focusDistance, look.aperture, 0, 0);
        next.scene = QVector4D(look.landscapeId(), look.relief, look.driverValue(look.dropTrigger, frame), 0);
        next.vortices = look.vortices();
        std::copy_n(u.controls, std::size(next.controls), next.controls);
        gold->present(next);
    } else if (gold) {
        delete std::exchange(gold, nullptr);
    }
#endif
    for (auto flight : flights)
        if (flight)
            flight->sync(u);
    update();
}

void Canvas::present(const Visual &visual, const Look &look, const Frame &frame, float time) {
    const auto scale = devicePixelRatioF();
    scene->present(history, visual, look, frame, time, scale);
    if (outgoing) {
        auto &old = outgoing->state;
        const qreal ms = old.clock.nsecsElapsed() * 1.e-6;
        if (ms >= old.durationMs) {
            finishTransition();
        } else {
            // The incoming scene stays opaque. Premultiplied source-over on
            // the outgoing scene gives complementary weights throughout.
            const qreal p = ms / old.durationMs;
            outgoing->setOpacity(1 - p * p * (3 - 2 * p));
            outgoing->setSize(scene->size());
            old.history.track(history->sources);
            outgoing->present(&old.history, old.visual, old.look, frame,
                              old.startTime + ms * .001 * old.look.speed, scale);
        }
    }
#ifdef MATRIX_VISUAL_DIRECT_TICK
    // The frame timer already batches updates into a single snapshot.
    // Let Qt process it on the next event loop turn. The normal 5 ms
    // coalescing delay can otherwise drop every second frame at 240 Hz.
    auto *widget = QQuickWidgetPrivate::get(this);
    if (widget->eventPending && widget->updateTimer.isActive())
        widget->updateTimer.start(0, Qt::PreciseTimer, this);
#endif
}
} // namespace Viz
