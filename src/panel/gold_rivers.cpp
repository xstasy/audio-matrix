#include "gold_rivers.h"
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>
#include <rhi/qrhi.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace Viz {
namespace {
using Binding = QRhiShaderResourceBinding;
using GP = QRhiGraphicsPipeline;
constexpr int nx = 256, ny = 144, nz = 28, particles = 786432;
constexpr int fieldBytes = nx * ny * nz * sizeof(float);
// The default camera only sees 70% of the simulation in each dimension.
// Allocate for fullscreen once, so resizing the widget needn't throw away
// the moving pigment. A 128 x 72 unit keeps every compute dispatch aligned.
QSize fieldSizeFor(QRhi *device, int displayWidth) {
    const auto type = device->driverInfo().deviceType;
    int limit = 43;
    if (type == QRhiDriverInfo::IntegratedDevice || type == QRhiDriverInfo::VirtualDevice)
        limit = 30;
    if (type == QRhiDriverInfo::CpuDevice)
        limit = 20;
    const int units = std::min({limit, device->resourceLimit(QRhi::TextureSizeMax) / 128,
                                std::max(22, int(std::ceil(displayWidth / (.70 * 128))))});
    return QSize(128 * units, 72 * units);
}
constexpr auto compute = Binding::ComputeStage;
constexpr auto draw = Binding::VertexStage | Binding::FragmentStage;

QShader shader(const QString &file) {
    QFile baked(":/visuals/gold/" + file + ".qsb");
    if (!baked.open(QIODevice::ReadOnly))
        return {};
    return QShader::fromSerialized(baked.readAll());
}

template <class Pipeline> struct Pass {
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<Pipeline> pipeline;

    bool bind(QRhi *device, std::initializer_list<Binding> resources) {
        bindings.reset(device->newShaderResourceBindings());
        bindings->setBindings(resources);
        return bindings->create();
    }
};

struct ComputePass : Pass<QRhiComputePipeline> {
    bool create(QRhi *device, const QString &name, std::initializer_list<Binding> resources) {
        if (!bind(device, resources))
            return false;
        pipeline.reset(device->newComputePipeline());
        pipeline->setShaderStage({QRhiShaderStage::Compute, shader(name + ".comp")});
        pipeline->setShaderResourceBindings(bindings.get());
        return pipeline->create();
    }

    void run(QRhiCommandBuffer *cb, int x = nx / 8, int y = ny / 4, int z = nz / 4) const {
        // QRhi inserts the storage barriers at pass boundaries.
        cb->beginComputePass();
        cb->setComputePipeline(pipeline.get());
        cb->setShaderResources();
        cb->dispatch(x, y, z);
        cb->endComputePass();
    }
};

struct DrawPass : Pass<GP> {
    bool create(QRhi *device, QRhiRenderTarget *target, const QString &vertex, const QString &fragment,
                std::initializer_list<Binding> resources, int attachments = 1, bool additive = false) {
        if (!bind(device, resources))
            return false;
        pipeline.reset(device->newGraphicsPipeline());
        pipeline->setShaderStages(
            {{QRhiShaderStage::Vertex, shader(vertex)}, {QRhiShaderStage::Fragment, shader(fragment)}});
        pipeline->setShaderResourceBindings(bindings.get());
        pipeline->setRenderPassDescriptor(target->renderPassDescriptor());
        GP::TargetBlend blend;
        if (additive) {
            blend.enable = true;
            blend.srcColor = blend.dstColor = blend.srcAlpha = blend.dstAlpha = GP::One;
        }
        const std::array<GP::TargetBlend, 4> blends{blend, blend, blend, blend};
        Q_ASSERT(attachments > 0 && attachments <= int(blends.size()));
        pipeline->setTargetBlends(blends.begin(), blends.begin() + attachments);
        return pipeline->create();
    }

    void run(QRhiCommandBuffer *cb, QRhiRenderTarget *target, int vertices, int instances = 1) const {
        const auto size = target->pixelSize();
        cb->beginPass(target, Qt::transparent, {1, 0});
        cb->setGraphicsPipeline(pipeline.get());
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources();
        cb->draw(vertices, instances);
        cb->endPass();
    }
};

struct Surface {
    QRhi *device;
    const QSize size;
    std::unique_ptr<QRhiBuffer> uniform, velocity, advected, divergence, pressureA, pressureB, grains;
    std::unique_ptr<QRhiTexture> terrain, lighting, pigment, freshBed, freshPlume, flecks;
    struct Layers {
        std::unique_ptr<QRhiTexture> bed, plume, displacement;
        std::array<QRhiTexture *, 3> persistent() const {
            return {bed.get(), plume.get(), displacement.get()};
        }
    } layers[2];
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiRenderPassDescriptor> descriptor;
    std::unique_ptr<QRhiTextureRenderTarget> accumulation;
    // The camera stores unclipped color and signed circle of confusion at
    // the output resolution. Resizing this target leaves both currents intact.
    std::unique_ptr<QRhiTexture> sensor, suspended, plumeBlur;
    std::unique_ptr<QRhiRenderPassDescriptor> sensorDescriptor;
    std::unique_ptr<QRhiTextureRenderTarget> sensorTarget;
    ComputePass sculpt, shadow, flow, diverge, forward, backward, project, carry;
    ComputePass paint[2];
    DrawPass splat, finish[2], lens;
    Surface(QRhi *rhi, QSize extent) : device(rhi), size(extent) {}

    bool resizeSensor(QSize output) {
        if (sensor->pixelSize() == output)
            return true;
        for (auto *texture : {sensor.get(), suspended.get(), plumeBlur.get()}) {
            texture->setPixelSize(output);
            if (!texture->create())
                return false;
        }
        return sensorTarget->create();
    }

    bool create(QRhiRenderTarget *target) {
        auto storage = [&](auto &buffer, int size) {
            buffer.reset(device->newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, size));
            return buffer->create();
        };
        uniform.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(GoldFrame)));
        if (!uniform->create() || !storage(velocity, 4 * fieldBytes) || !storage(advected, 4 * fieldBytes) ||
            !storage(divergence, fieldBytes) || !storage(pressureA, fieldBytes) ||
            !storage(pressureB, fieldBytes) || !storage(grains, particles * 12 * sizeof(float)))
            return false;

        terrain.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::UsedWithLoadStore));
        lighting.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::UsedWithLoadStore));
        pigment.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::RenderTarget));
        freshBed.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::RenderTarget));
        freshPlume.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::RenderTarget));
        flecks.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::RenderTarget));
        for (auto &pair : layers) {
            const auto usage = QRhiTexture::UsedWithLoadStore | QRhiTexture::UsedAsTransferSource;
            pair.bed.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, usage));
            pair.plume.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, usage));
            pair.displacement.reset(device->newTexture(QRhiTexture::RGBA16F, size, 1, usage));
            if (!pair.bed->create() || !pair.plume->create() || !pair.displacement->create())
                return false;
        }
        sampler.reset(device->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                         QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!terrain->create() || !lighting->create() || !pigment->create() || !sampler->create() ||
            !freshBed->create() || !freshPlume->create() || !flecks->create())
            return false;
        QRhiTextureRenderTargetDescription outputs;
        outputs.setColorAttachments({QRhiColorAttachment(pigment.get()), QRhiColorAttachment(freshBed.get()),
                                     QRhiColorAttachment(freshPlume.get()), QRhiColorAttachment(flecks.get())});
        accumulation.reset(device->newTextureRenderTarget(outputs));
        descriptor.reset(accumulation->newCompatibleRenderPassDescriptor());
        accumulation->setRenderPassDescriptor(descriptor.get());
        if (!accumulation->create())
            return false;

        const auto frameSize = target->pixelSize();
        sensor.reset(device->newTexture(QRhiTexture::RGBA16F, frameSize, 1, QRhiTexture::RenderTarget));
        suspended.reset(device->newTexture(QRhiTexture::RGBA16F, frameSize, 1, QRhiTexture::RenderTarget));
        const auto radiusFormat = device->isTextureFormatSupported(QRhiTexture::R16F, QRhiTexture::RenderTarget)
                                      ? QRhiTexture::R16F : QRhiTexture::RGBA16F;
        plumeBlur.reset(device->newTexture(radiusFormat, frameSize, 1, QRhiTexture::RenderTarget));
        if (!sensor->create() || !suspended->create() || !plumeBlur->create())
            return false;
        QRhiTextureRenderTargetDescription camera;
        camera.setColorAttachments({QRhiColorAttachment(sensor.get()), QRhiColorAttachment(suspended.get()),
                                    QRhiColorAttachment(plumeBlur.get())});
        sensorTarget.reset(device->newTextureRenderTarget(camera));
        sensorDescriptor.reset(sensorTarget->newCompatibleRenderPassDescriptor());
        sensorTarget->setRenderPassDescriptor(sensorDescriptor.get());
        if (!sensorTarget->create())
            return false;

        const auto u = Binding::uniformBuffer(0, compute, uniform.get());
        const auto bed = Binding::sampledTexture(1, compute, terrain.get(), sampler.get());
        auto read = [](int n, auto &buffer) { return Binding::bufferLoad(n, compute, buffer.get()); };
        auto write = [](int n, auto &buffer) { return Binding::bufferStore(n, compute, buffer.get()); };
        if (!sculpt.create(device, "terrain", {u, Binding::imageStore(1, compute, terrain.get(), 0)}) ||
            !shadow.create(device, "shadow", {u, bed, Binding::imageStore(2, compute, lighting.get(), 0)}) ||
            !flow.create(device, "flow", {u, bed, read(2, velocity), write(3, advected)}) ||
            !diverge.create(device, "divergence", {u, bed, read(2, advected), write(3, divergence)}) ||
            !forward.create(device, "pressure",
                            {u, bed, read(2, divergence), read(3, pressureA), write(4, pressureB)}) ||
            !backward.create(device, "pressure",
                             {u, bed, read(2, divergence), read(3, pressureB), write(4, pressureA)}) ||
            !project.create(device, "project",
                            {u, bed, read(2, advected), read(3, pressureA), write(4, velocity)}) ||
            !carry.create(device, "pigment",
                          {u, bed, read(2, velocity), Binding::bufferLoadStore(3, compute, grains.get())}))
            return false;

        auto sample = [&](int n, auto &texture, Binding::StageFlags stage = Binding::FragmentStage) {
            return Binding::sampledTexture(n, stage, texture.get(), sampler.get());
        };
        auto params = Binding::uniformBuffer(0, draw, uniform.get());
        // Swap both sheets and their displacement together so the camera
        // always samples movement and pigment from the same time step.
        for (int i = 0; i < 2; ++i) {
            auto &from = layers[1 - i];
            auto &to = layers[i];
            if (!paint[i].create(device, "paint",
                                 {u, bed, read(2, velocity), sample(3, freshBed, compute),
                                  sample(4, freshPlume, compute), sample(5, from.bed, compute),
                                  sample(6, from.plume, compute),
                                  Binding::imageStore(7, compute, to.bed.get(), 0),
                                  Binding::imageStore(8, compute, to.plume.get(), 0),
                                  sample(9, from.displacement, compute),
                                  Binding::imageStore(10, compute, to.displacement.get(), 0)}) ||
                !finish[i].create(device, sensorTarget.get(), "fullscreen.vert", "finish.frag",
                                  {params, sample(1, terrain), sample(2, lighting), sample(3, pigment),
                                   sample(4, to.bed), sample(5, to.plume), sample(6, flecks),
                                   sample(7, to.displacement)}, 3))
                return false;
        }
        if (!lens.create(device, target, "fullscreen.vert", "lens.frag",
                         {params, sample(1, sensor), sample(2, suspended), sample(3, plumeBlur)}))
            return false;
        return splat.create(device, accumulation.get(), "splat.vert", "splat.frag",
                            {params, Binding::bufferLoad(1, Binding::VertexStage, grains.get()),
                             sample(2, lighting, Binding::VertexStage),
                             sample(3, terrain, Binding::VertexStage)},
                            4, true);
    }
    std::array<QRhiBuffer *, 3> persistent() const { return {velocity.get(), pressureA.get(), grains.get()}; }
};

struct Snapshot {
    QSize size;
    std::array<QByteArray, 3> data;
    std::array<QByteArray, 3> paint;
    QVector2D landscape;
    int seed = -1;
    float time = 0;
    unsigned tick = 0;
    int inlet = 0;
};
class GoldRenderer;
} // namespace

struct GoldState {
    int displayWidth = 0;
    QSize fieldSize;
    GoldFrame input;
    GoldRenderer *renderer = nullptr;
    Snapshot restore;
    bool failed = false;
};

namespace {
class GoldRenderer final : public QQuickRhiItemRenderer {
    std::shared_ptr<GoldState> state;
    std::unique_ptr<Surface> gpu;
    GoldFrame frame;
    QVector2D landscape;
    int seed = -1;
    float time = 0;
    unsigned tick = 0;
    int inlet = 0;
    QVector2D span;
    QVector3D light;

  public:
    explicit GoldRenderer(std::shared_ptr<GoldState> owner) : state(std::move(owner)) {
        state->renderer = this;
    }
    ~GoldRenderer() override {
        if (state->renderer == this)
            state->renderer = nullptr;
    }

    void initialize(QRhiCommandBuffer *) override {
        if (gpu && gpu->device == rhi() && !state->failed) {
            state->failed = !gpu->resizeSensor(renderTarget()->pixelSize());
            return;
        }
        auto extent = fieldSizeFor(rhi(), qMax(state->displayWidth, renderTarget()->pixelSize().width()));
        if (!state->restore.size.isEmpty() && state->restore.size.width() <= rhi()->resourceLimit(QRhi::TextureSizeMax))
            extent = state->restore.size;
        gpu = std::make_unique<Surface>(rhi(), extent);
        seed = -1;
        state->failed = !GoldItem::supported(rhi()) || !gpu->create(renderTarget());
        if (state->failed && extent.width() > 2560 && GoldItem::supported(rhi())) {
            // Smaller adapters may advertise large textures but lack space
            // for both depth layers and the accumulation targets together.
            gpu.reset();
            gpu = std::make_unique<Surface>(rhi(), QSize(2560,1440));
            state->failed = !gpu->create(renderTarget());
        }
        state->fieldSize = state->failed ? QSize() : gpu->size;
        if (state->failed)
            qWarning() << "Gold Rivers could not initialize the GPU simulation";
    }

    void synchronize(QQuickRhiItem *) override {
        frame = state->input;
    }

    void render(QRhiCommandBuffer *cb) override {
        if (state->failed)
            return;
        auto &s = *gpu;
        auto *updates = rhi()->nextResourceUpdateBatch();
        const auto &p = frame.controls;
        const int nextSeed = qRound(p[8]);
        const float ratio = frame.view.x() * (9.f / 16.f);
        // Match terrainSpan(). Resizing inside the padded region needs no rebake.
        const auto extent = [&](float a) { return qMax(1.f, .025f + .70f * qMax(1.f, a) / frame.view.y()); };
        const QVector2D bounds(extent(ratio), extent(1 / ratio));
        const QVector3D key(p[9] > .0001f, p[10], p[11]);
        const QVector2D nextLandscape(frame.scene.x(), frame.scene.y());
        bool reset = nextSeed != seed || nextLandscape != landscape;
        const bool rebuild = reset || bounds != span;
        if (seed == -1 && state->restore.seed == nextSeed && state->restore.size == s.size &&
            state->restore.landscape == nextLandscape) {
            auto &resume = state->restore;
            const auto buffers = s.persistent();
            for (size_t i = 0; i < buffers.size(); ++i)
                updates->uploadStaticBuffer(buffers[i], resume.data[i].constData());
            tick = resume.tick;
            inlet = resume.inlet;
            const auto sheets = s.layers[tick % 2].persistent();
            for (size_t i = 0; i < sheets.size(); ++i) {
                QRhiTextureUploadEntry entry(0, 0, QRhiTextureSubresourceUploadDescription(resume.paint[i]));
                updates->uploadTexture(sheets[i], QRhiTextureUploadDescription(entry));
            }
            time = resume.time;
            reset = false;
        }
        state->restore = {};
        if (reset) {
            tick = 0;
            inlet = 0;
            time = frame.clock.x();
            const QByteArray clear(fieldBytes, 0);
            updates->uploadStaticBuffer(s.pressureA.get(), clear.constData());
        }
        const float dt = std::clamp(frame.clock.x() - time, 0.f, .05f);
        time = frame.clock.x();
        frame.clock = QVector4D(time, dt, reset, float(tick));
        if (frame.pulse.y() > 0 && (dt > 0 || reset)) {
            inlet = inlet % 3 + 1;
            frame.pulse.setY(inlet);
            // Several synchronizations can precede a single advancing frame.
            state->input.pulse.setY(0);
        }
        frame.view.setW(rhi()->isYUpInFramebuffer());
        frame.material.setY(s.size.width());
        frame.material.setZ(s.size.height());
        frame.lens.setZ(s.sensor->pixelSize().width());
        frame.lens.setW(s.sensor->pixelSize().height());
        updates->updateDynamicBuffer(s.uniform.get(), 0, sizeof(frame), &frame);
        cb->resourceUpdate(updates);
        if (rebuild)
            s.sculpt.run(cb, s.size.width() / 8, s.size.height() / 8, 1);
        if (rebuild || key != light)
            s.shadow.run(cb, s.size.width() / 8, s.size.height() / 8, 1);
        seed = nextSeed;
        landscape = nextLandscape;
        span = bounds;
        light = key;
        if (reset || dt > 0) {
            s.flow.run(cb);
            s.diverge.run(cb);
            // Ten Jacobi sweeps, starting with the previous projected frame.
            for (int i = 0; i < 5; ++i) {
                s.forward.run(cb);
                s.backward.run(cb);
            }
            s.project.run(cb);
            s.carry.run(cb, particles / 128, 1, 1);
            ++tick;
        }
        s.splat.run(cb, s.accumulation.get(), 6, particles);
        if (reset || dt > 0)
            s.paint[tick % 2].run(cb, s.size.width() / 8, s.size.height() / 8, 1);
        s.finish[tick % 2].run(cb, s.sensorTarget.get(), 3);
        s.lens.run(cb, renderTarget(), 3);
    }

    Snapshot snapshot() const {
        // QQuickWidget renders on the GUI thread. Window transfers happen
        // between frames. Never keep a QRhi object from the other window.
        if (!gpu || seed < 0 || state->failed || gpu->device->isRecordingFrame() ||
            !gpu->device->isFeatureSupported(QRhi::ReadBackNonUniformBuffer))
            return {};
        QRhiCommandBuffer *cb = nullptr;
        if (gpu->device->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
            return {};
        std::array<QRhiReadbackResult, 3> results;
        std::array<QRhiReadbackResult, 3> film;
        auto *updates = gpu->device->nextResourceUpdateBatch();
        const auto buffers = gpu->persistent();
        for (size_t i = 0; i < buffers.size(); ++i)
            updates->readBackBuffer(buffers[i], 0, buffers[i]->size(), &results[i]);
        const auto sheets = gpu->layers[tick % 2].persistent();
        for (size_t i = 0; i < sheets.size(); ++i)
            updates->readBackTexture(QRhiReadbackDescription(sheets[i]), &film[i]);
        cb->resourceUpdate(updates);
        if (gpu->device->endOffscreenFrame() != QRhi::FrameOpSuccess)
            return {};
        Snapshot copy;
        copy.size = gpu->size;
        for (size_t i = 0; i < buffers.size(); ++i) {
            if (results[i].data.size() != buffers[i]->size())
                return {};
            copy.data[i] = std::move(results[i].data);
        }
        copy.seed = seed;
        copy.landscape = landscape;
        for (size_t i = 0; i < film.size(); ++i) {
            if (film[i].data.size() != copy.size.width() * copy.size.height() * 8)
                return {};
            copy.paint[i] = std::move(film[i].data);
        }
        copy.inlet = inlet;
        copy.tick = tick;
        copy.time = time;
        return copy;
    }
};
} // namespace

GoldItem::GoldItem(QQuickItem *parent) : QQuickRhiItem(parent), state(std::make_shared<GoldState>()) {
    for (auto *screen : QGuiApplication::screens()) {
        const QSize px = screen->size() * screen->devicePixelRatio();
        state->displayWidth = qMax(state->displayWidth, qMin(px.width(), qRound(px.height()*16./9.)));
    }
    setZ(-1);
    setSize(parent->size());
}
bool GoldItem::supported(QRhi *device) {
    return device && device->backend() != QRhi::Null && device->isFeatureSupported(QRhi::Compute) &&
           device->isFeatureSupported(QRhi::Instancing) &&
           device->resourceLimit(QRhi::MaxColorAttachments) >= 4 &&
           device->isTextureFormatSupported(QRhiTexture::RGBA16F, QRhiTexture::UsedWithLoadStore) &&
           device->isTextureFormatSupported(QRhiTexture::RGBA16F, QRhiTexture::RenderTarget);
}
bool GoldItem::failed() const { return state->failed; }
QSize GoldItem::fieldSize() const { return state->fieldSize; }
void GoldItem::present(GoldFrame frame) {
    const auto &prev = state->input;
    const bool hit = frame.pulse.x() > .15f && frame.pulse.x() > prev.pulse.x() + .075f;
    frame.pulse.setY(hit || prev.pulse.y() > 0);
    frame.controls[8] = std::round(frame.controls[8]);
    state->input = frame;
    setSize(parentItem()->size());
    update();
}
void GoldItem::transferFrom(GoldItem *source) {
    auto &old = *source->state;
    state->input = old.input;
    state->restore = old.renderer ? old.renderer->snapshot() : std::move(old.restore);
}
QQuickRhiItemRenderer *GoldItem::createRenderer() { return new GoldRenderer(state); }
} // namespace Viz
