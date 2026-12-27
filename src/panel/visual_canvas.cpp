#include "visual_canvas.h"
#include <QDateTime>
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
#include <QSGOpacityNode>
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

namespace Viz {
namespace {
// std140 layout shared by canvas.vert and header.glsl. No live audio is read
// from the render callback. A node receives one snapshot during Qt Quick sync.
struct Uniforms {
    float matrix[16]{};
    QVector4D viewport, audio, base, scene;
    float controls[maxControls]{};
    QVector4D data[256], clock, peaks, stereo[128];
};
static_assert(sizeof(Uniforms) == (16 + 16 + maxControls + 1024 + 8 + 512) * sizeof(float));

struct Material : QSGMaterial {
    QString group;
    Uniforms uniforms;
    std::unique_ptr<QSGTexture> mask;
    qint64 maskKey = 0;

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
        if (binding != 1)
            return;
        auto mask = static_cast<Material *>(next)->mask.get();
        if (mask)
            mask->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = mask;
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

// Render plain text once per track, independent of window size. Keep the
// outline in the image so the letters stand out against bright scenes too.
QImage titleImage(QStringList lines) {
    QFont font("Noto Sans");
    font.setWeight(QFont::Bold);
    font.setPixelSize(120);
    const QFontMetrics metrics(font);
    int width = 1;
    for (auto &line : lines) {
        line = metrics.elidedText(line, Qt::ElideRight, 2800);
        width = qMax(width, metrics.horizontalAdvance(line));
    }
    const int height = metrics.height();
    QImage image(width + 64, height * int(lines.size()) + 32, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    int y = 16 + metrics.ascent();
    for (const auto &line : lines) {
        const QPointF baseline((image.width() - metrics.horizontalAdvance(line)) * .5, y);
        QPainterPath path;
        path.addText(baseline, font, line);
        painter.strokePath(path, QPen(QColor(0, 0, 0, 68), 29, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.strokePath(path, QPen(QColor(0, 0, 0, 212), 13, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setPen(Qt::white);
        painter.drawText(baseline, line);
        y += height;
    }
    return image;
}

// All copies in one lane share a single texture. Only their transforms
// and opacities change on the render thread during normal playback.
struct TitleNode final : QSGNode {
    struct Copy {
        QSGTransformNode *pose;
        QSGOpacityNode *fade;
    };
    std::array<Copy, 3> copies{};
    qint64 key;
    TitleNode(QQuickWindow *window, QSGTexture *texture, const QImage &image, int count)
        : key(image.cacheKey()) {
        for (int i = 0; i < count; ++i) {
            auto &copy = copies[i];
            copy.pose = new QSGTransformNode;
            copy.fade = new QSGOpacityNode;
            auto label = window->createImageNode();
            label->setTexture(texture);
            label->setOwnsTexture(i == count - 1);
            label->setFiltering(QSGTexture::Linear);
            label->setMipmapFiltering(QSGTexture::Linear);
            label->setRect(-image.width() * .5, -image.height() * .5, image.width(), image.height());
            copy.fade->appendChildNode(label);
            copy.pose->appendChildNode(copy.fade);
            appendChildNode(copy.pose);
        }
    }
};

// Children of the scene item are independent of its letter/history sampler
// and survive a change of shader group.
class FlyingTitle final : public QQuickItem {
    QImage ink, image;
    QColor tint;
    int lane, count;
    float heightFraction;
    float time = 0, level = 0, beat = 0;

  public:
    FlyingTitle(QQuickItem *parent, const QStringList &lines, int index, bool pair)
        : QQuickItem(parent), ink(titleImage(lines)), lane(index), count(pair ? 2 : 3),
          heightFraction(lines.size() == 2 ? .226f : .138f) {
        setFlag(ItemHasContents);
    }

    void sync(const Uniforms &u) {
        setSize(parentItem()->size());
        time = u.viewport.y();
        level = u.audio.x();
        beat = u.base.w();
        const auto color = QColor::fromRgbF(u.base.x(), u.base.y(), u.base.z());
        if (tint != color) {
            tint = color;
            image = ink;
            QPainter painter(&image);
            painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
            QLinearGradient gradient(0, 0, image.width(), image.height());
            const float hue = std::fmod(u.scene.w() + lane * .16f, 1.f);
            gradient.setColorAt(0, QColor::fromHsvF(hue, .9, 1., .42));
            gradient.setColorAt(.5, QColor::fromHsvF(hue, .45, 1., .1));
            gradient.setColorAt(1, QColor::fromHsvF(std::fmod(hue + .11f, 1.f), .95, 1., .43));
            painter.fillRect(image.rect(), gradient);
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
            node = new TitleNode(window(), texture, image, count);
        }
        const bool pair = count == 2;
        const float center = pair ? .265f + lane * .47f : .5f;
        const float maxWidth = width() * (pair ? .41f : .66f);
        const float size = qMin(maxWidth / image.width(), float(height()) * heightFraction / image.height());
        for (int i = 0; i < count; ++i) {
            const float age = std::fmod(time * .132f + .58f + lane * .17f + float(i) / count, 1.f);
            const float phase = time * .47f + i * 2.1f + lane * 1.6f;
            const float x = center + (pair ? .034f : .128f) * std::sin(phase);
            const float y = .84f - .71f * age + .022f * std::cos(phase * 1.6f) - .012f * beat;
            const float approach = (.49f + .045f * level + .025f * beat) / (1.2f - .66f * age);
            QMatrix4x4 pose;
            pose.translate(width() * x, height() * y);
            pose.rotate(5.f * std::sin(phase * .82f), 0, 0, 1);
            pose.scale(size * approach, size * approach * (.96f + .04f * std::cos(phase)));
            node->copies[i].pose->setMatrix(pose);
            const float fade = qMin(1.f, qMin(age * 3.6f, (1.f - age) * 4.5f));
            node->copies[i].fade->setOpacity(fade * fade * (3 - 2 * fade) * (.58f + .36f * age + .06f * level));
        }
        return node;
    }
};
} // namespace

class SceneItem final : public QQuickItem {
  public:
    QString group;
    QStringList titles;
    std::array<FlyingTitle *, 2> flights{};
    Uniforms uniforms;
    QImage mask = textMask({});
    explicit SceneItem(QQuickItem *parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto *node = static_cast<QSGGeometryNode *>(old);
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
            node->setMaterial(new Material(group));
            node->setFlag(QSGNode::OwnsMaterial);
        }
        auto material = static_cast<Material *>(node->material());
        if (material->maskKey != mask.cacheKey()) {
            material->mask.reset(window()->createTextureFromImage(mask));
            if (material->mask)
                material->mask->setFiltering(QSGTexture::Linear);
            material->maskKey = mask.cacheKey();
        }
        material->uniforms = uniforms;
        QSGGeometry::updateTexturedRectGeometry(node->geometry(), boundingRect(), QRectF(0, 0, 1, 1));
        node->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        return node;
    }
};

void Canvas::configureGraphics() {
    // Respect explicit Qt overrides and the offscreen test backend.
    if (qEnvironmentVariableIsSet("QSG_RHI_BACKEND") || qEnvironmentVariableIsSet("QT_QUICK_BACKEND"))
        return;
    const auto platform = QGuiApplication::platformName();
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
    : QQuickWidget(parent), scene(new SceneItem(quickWindow()->contentItem())),
      history(session ? session : &local) {
    setClearColor(QColor("#050611"));
    setResizeMode(SizeRootObjectToView);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    scene->setSize(size());
}

void Canvas::resizeEvent(QResizeEvent *event) {
    QQuickWidget::resizeEvent(event);
    scene->setSize(size());
}

void Canvas::setFlyingTitles(const QStringList &titles) {
    if (scene->titles == titles)
        return;
    const auto count = qMin(2, int(titles.size()));
    for (int i = 0; i < 2; ++i) {
        auto &flight = scene->flights[i];
        if (i < count && scene->titles.size() == count && scene->titles.at(i) == titles.at(i))
            continue;
        delete flight;
        flight = nullptr;
        if (i < count) {
            // A missing artist or title leaves one centered line. Punctuation
            // inside either field is part of the name, never a separator.
            const auto lines = titles.at(i).split('\n', Qt::SkipEmptyParts).mid(0, 2);
            if (lines.isEmpty())
                continue;
            flight = new FlyingTitle(scene, lines, i, count == 2);
            flight->sync(scene->uniforms);
        }
    }
    scene->titles = titles.first(count);
}

void Canvas::present(const Visual &visual, const Look &look, const Frame &frame, float time) {
    auto &u = scene->uniforms;
    const auto scale = devicePixelRatioF();
    u.viewport = QVector4D(1, time, width() * scale, height() * scale);
    const auto amplify = [&](float value) { return std::clamp(value * look.sensitivity, -1.f, 1.f); };
    u.audio = QVector4D(amplify(frame.level), amplify(frame.bass), amplify(frame.mid), amplify(frame.high));
    u.peaks = QVector4D(amplify(frame.peakL), amplify(frame.peakR), 0, 0);
    u.base = QVector4D(look.color.redF(), look.color.greenF(), look.color.blueF(), amplify(frame.beat));
    u.scene = QVector4D(visual.index, look.zoom, look.brightness, qMax(0.f, look.color.hsvHueF()));
    for (int i = 0; i < maxControls; ++i)
        u.controls[i] = i < visual.controls.size() ? visual.modulated(i, look, frame) : 0.f;
    for (int i = 0; i < 256; ++i) {
        const int n = i * 2;
        u.stereo[i / 2][(i % 2) * 2] = amplify(frame.waveL[n]);
        u.stereo[i / 2][(i % 2) * 2 + 1] = amplify(frame.waveR[n]);
        const float l = amplify(qMax(frame.left[n], frame.left[n + 1]));
        const float r = amplify(qMax(frame.right[n], frame.right[n + 1]));
        u.data[i] = QVector4D(qMax(l, r), amplify(.5f * (frame.waveL[n] + frame.waveR[n])), l, r);
    }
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
        else {
            std::array<History::Bin, 256> bins;
            for (int i = 0; i < 256; ++i) {
                const auto &pair = u.stereo[i / 2];
                const auto &s = u.data[i];
                bins[i] = {scope ? pair[(i % 2) * 2] : s.z(), scope ? pair[(i % 2) * 2 + 1] : s.w(), s.x()};
            }
            history->push(bins, ms, scope);
        }
        scene->mask = history->image;
        usingHistory = true;
    } else {
        const QString key = previous + QChar(0) + text;
        if (usingHistory || key != lettering)
            scene->mask = previous.isEmpty() ? textMask(text) : flipMask(previous, text);
        history->clear();
        usingHistory = false;
        lettering = key;
    }
    scene->group = visual.group;
    if (!scene->titles.isEmpty())
        for (auto flight : scene->flights)
            if (flight)
                flight->sync(u);
    scene->update();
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
