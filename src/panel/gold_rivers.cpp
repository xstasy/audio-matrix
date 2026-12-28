#include "gold_rivers.h"
#include <QFile>
#include <QQuickWindow>
#include <rhi/qrhi.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace Viz {
namespace {
using Binding = QRhiShaderResourceBinding;
using GP = QRhiGraphicsPipeline;
constexpr int nx = 144, ny = 80, nz = 16, particles = 393216;
constexpr int fieldBytes = nx * ny * nz * sizeof(float);
constexpr QSize rockSize(2048, 1152), paintSize(1536, 864);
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
                std::initializer_list<Binding> resources, bool additive = false) {
        if (!bind(device, resources))
            return false;
        pipeline.reset(device->newGraphicsPipeline());
        pipeline->setShaderStages(
            {{QRhiShaderStage::Vertex, shader(vertex)}, {QRhiShaderStage::Fragment, shader(fragment)}});
        pipeline->setShaderResourceBindings(bindings.get());
        pipeline->setRenderPassDescriptor(target->renderPassDescriptor());
        if (additive) {
            GP::TargetBlend blend;
            blend.enable = true;
            blend.srcColor = blend.dstColor = blend.srcAlpha = blend.dstAlpha = GP::One;
            pipeline->setTargetBlends({blend});
        }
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
    std::unique_ptr<QRhiBuffer> uniform, velocity, advected, divergence, pressureA, pressureB, grains;
    std::unique_ptr<QRhiTexture> terrain, lighting, pigment;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiRenderPassDescriptor> descriptor;
    std::unique_ptr<QRhiTextureRenderTarget> accumulation;
    ComputePass sculpt, shadow, flow, diverge, forward, backward, project, carry;
    DrawPass splat, finish;
    explicit Surface(QRhi *rhi) : device(rhi) {}

    bool create(QRhiRenderTarget *target) {
        auto storage = [&](auto &buffer, int size) {
            buffer.reset(device->newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, size));
            return buffer->create();
        };
        uniform.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(GoldFrame)));
        if (!uniform->create() || !storage(velocity, 4 * fieldBytes) || !storage(advected, 4 * fieldBytes) ||
            !storage(divergence, fieldBytes) || !storage(pressureA, fieldBytes) ||
            !storage(pressureB, fieldBytes) || !storage(grains, particles * 8 * sizeof(float)))
            return false;

        terrain.reset(device->newTexture(QRhiTexture::RGBA16F, rockSize, 1, QRhiTexture::UsedWithLoadStore));
        lighting.reset(device->newTexture(QRhiTexture::RGBA16F, rockSize, 1, QRhiTexture::UsedWithLoadStore));
        pigment.reset(device->newTexture(QRhiTexture::RGBA16F, paintSize, 1, QRhiTexture::RenderTarget));
        sampler.reset(device->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                         QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!terrain->create() || !lighting->create() || !pigment->create() || !sampler->create())
            return false;
        accumulation.reset(device->newTextureRenderTarget(QRhiColorAttachment(pigment.get())));
        descriptor.reset(accumulation->newCompatibleRenderPassDescriptor());
        accumulation->setRenderPassDescriptor(descriptor.get());
        if (!accumulation->create())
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

        auto sample = [&](int n, auto &texture) {
            return Binding::sampledTexture(n, Binding::FragmentStage, texture.get(), sampler.get());
        };
        auto params = Binding::uniformBuffer(0, draw, uniform.get());
        return splat.create(device, accumulation.get(), "splat.vert", "splat.frag",
                            {params, Binding::bufferLoad(1, Binding::VertexStage, grains.get()),
                             Binding::sampledTexture(2, Binding::VertexStage, lighting.get(), sampler.get())},
                            true) &&
               finish.create(device, target, "fullscreen.vert", "finish.frag",
                             {params, sample(1, terrain), sample(2, lighting), sample(3, pigment)});
    }
    std::array<QRhiBuffer *, 3> persistent() const { return {velocity.get(), pressureA.get(), grains.get()}; }
};

struct Snapshot {
    std::array<QByteArray, 3> data;
    int seed = -1;
    float time = 0;
    unsigned tick = 0;
};
class GoldRenderer;
} // namespace

struct GoldState {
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
    int seed = -1;
    float time = 0;
    unsigned tick = 0;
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
        if (gpu && gpu->device == rhi())
            return;
        gpu = std::make_unique<Surface>(rhi());
        seed = -1;
        state->failed = !GoldItem::supported(rhi()) || !gpu->create(renderTarget());
        if (state->failed)
            qWarning() << "Gold Rivers could not initialize the GPU simulation";
    }

    void synchronize(QQuickRhiItem *) override {
        frame = state->input;
        state->input.pulse.setY(0);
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
        const bool rebuild = nextSeed != seed || bounds != span;
        bool reset = nextSeed != seed;
        if (seed == -1 && state->restore.seed == nextSeed) {
            auto &resume = state->restore;
            const auto buffers = s.persistent();
            for (size_t i = 0; i < buffers.size(); ++i)
                updates->uploadStaticBuffer(buffers[i], resume.data[i].constData());
            tick = resume.tick;
            time = resume.time;
            reset = false;
        }
        state->restore = {};
        if (reset) {
            tick = 0;
            time = frame.clock.x();
            const QByteArray clear(fieldBytes, 0);
            updates->uploadStaticBuffer(s.pressureA.get(), clear.constData());
        }
        const float dt = std::clamp(frame.clock.x() - time, 0.f, .05f);
        time = frame.clock.x();
        frame.clock = QVector4D(time, dt, reset, float(tick));
        frame.view.setW(rhi()->isYUpInFramebuffer());
        updates->updateDynamicBuffer(s.uniform.get(), 0, sizeof(frame), &frame);
        cb->resourceUpdate(updates);
        if (rebuild)
            s.sculpt.run(cb, rockSize.width() / 8, rockSize.height() / 8, 1);
        if (rebuild || key != light)
            s.shadow.run(cb, rockSize.width() / 8, rockSize.height() / 8, 1);
        seed = nextSeed;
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
        s.finish.run(cb, renderTarget(), 3);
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
        auto *updates = gpu->device->nextResourceUpdateBatch();
        const auto buffers = gpu->persistent();
        for (size_t i = 0; i < buffers.size(); ++i)
            updates->readBackBuffer(buffers[i], 0, buffers[i]->size(), &results[i]);
        cb->resourceUpdate(updates);
        if (gpu->device->endOffscreenFrame() != QRhi::FrameOpSuccess)
            return {};
        Snapshot copy;
        for (size_t i = 0; i < buffers.size(); ++i) {
            if (results[i].data.size() != buffers[i]->size())
                return {};
            copy.data[i] = std::move(results[i].data);
        }
        copy.seed = seed;
        copy.tick = tick;
        copy.time = time;
        return copy;
    }
};
} // namespace

GoldItem::GoldItem(QQuickItem *parent) : QQuickRhiItem(parent), state(std::make_shared<GoldState>()) {
    setZ(-1);
    setSize(parent->size());
}
bool GoldItem::supported(QRhi *device) {
    return device && device->backend() != QRhi::Null && device->isFeatureSupported(QRhi::Compute) &&
           device->isFeatureSupported(QRhi::Instancing) &&
           device->isTextureFormatSupported(QRhiTexture::RGBA16F, QRhiTexture::UsedWithLoadStore) &&
           device->isTextureFormatSupported(QRhiTexture::RGBA16F, QRhiTexture::RenderTarget);
}
bool GoldItem::failed() const { return state->failed; }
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
