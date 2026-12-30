#include "music_cues.h"
#include <QFile>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <fftw3.h>
#include <thread>
#include <vector>

namespace {
constexpr int window = 4096, hop = 960;
using Bands = std::array<float, 160>;

struct Model {
    float mean[480], scale[480];
    float w1[480][128], w2[128][64], w3[64][4];
    float b1[128], b2[64], b3[4];

    template <int N, int M>
    static void linear(const float (&x)[N], const float (&weights)[N][M], const float (&bias)[M],
                       float (&result)[M], bool relu = true) {
        std::copy_n(bias, M, result);
        for (int i = 0; i < N; ++i)
            if (x[i] != 0)
                for (int j = 0; j < M; ++j)
                    result[j] += x[i] * weights[i][j];
        if (relu)
            for (auto &v : result)
                v = std::max(0.f, v);
    }

    void predict(const Bands &a, const Bands &b, const Bands &c, float (&result)[4]) const {
        float total = 0;
        for (int i = 0; i < 160; ++i)
            total += a[i] + b[i] + c[i];
        const float gain = 3.e6f / std::max(total, 1.e-8f);
        float input[480], first[128], second[64];
        for (int i = 0; i < 160; ++i) {
            const float p = std::log1p(gain * a[i]), q = std::log1p(gain * b[i]), r = std::log1p(gain * c[i]);
            input[i] = r;
            input[i + 160] = r - q;
            input[i + 320] = q - p;
        }
        for (int i = 0; i < 480; ++i)
            input[i] = (input[i] - mean[i]) * scale[i];
        linear(input, w1, b1, first);
        linear(first, w2, b2, second);
        linear(second, w3, b3, result, false);
        for (auto &v : result)
            v = 1.f / (1.f + std::exp(-v));
    }
};

const Model *loadModel() {
    static Model model;
    static const bool valid = [] {
        QFile file(":/music/music_cues.f32");
        return file.open(QFile::ReadOnly) && file.size() == sizeof(model) &&
               file.read(reinterpret_cast<char *>(&model), sizeof(model)) == sizeof(model);
    }();
    return valid ? &model : nullptr;
}

struct Activity {
    float confidence = 0, level = 0, baseline = 0;
    bool present = false;
    qint64 attack = 0;
    QJsonObject update(float score, float energy, qint64 stamp) {
        confidence += .35f * (score - confidence);
        present = confidence > (present ? .45f : .65f);
        const float next = std::clamp(energy, 0.f, 1.f);
        // A new part or a new rise above its own recent energy. The timestamp
        // is also an event ID, so repeated visual frames cannot retrigger it.
        if (present && next > .06f && (next > baseline * 1.48f + .025f || level == 0) && stamp - attack >= 95)
            attack = stamp;
        baseline += .17f * (next - baseline);
        level = present ? std::max(next, level * .84f) : 0;
        return {{"present", present}, {"confidence", confidence}, {"intensity", level}, {"attackMs", attack}};
    }
};
} // namespace

struct MusicCues::Impl {
    struct Job {
        std::vector<float> mono;
        qint64 first = 0;
        quint64 generation = 0;
    };
    const Model *model = loadModel();
    std::mutex mutex;
    std::condition_variable wake;
    Job pending;
    bool stop = false;
    quint64 generation = 1;
    QJsonObject result;
    qint64 published = 0;
    float ring[window]{}, input[window], taper[window];
    fftwf_complex output[window / 2 + 1];
    fftwf_plan plan = fftwf_plan_dft_r2c_1d(window, input, output, FFTW_ESTIMATE);
    std::array<int, 161> edges;
    Bands history[5]{};
    Activity parts[2];
    int head = 0, samples = 0, seen = 0;
    std::thread worker;

    Impl() {
        for (int i = 0; i < window; ++i)
            taper[i] = .5f - .5f * std::cos(2 * M_PI * i / (window - 1));
        for (int i = 0; i <= 160; ++i)
            edges[i] = std::lround(40 * std::pow(1064. / 40, i / 160.) - 40);
        if (model && plan)
            worker = std::thread([this] { run(); });
    }
    ~Impl() {
        {
            std::lock_guard lock(mutex);
            stop = true;
        }
        wake.notify_one();
        if (worker.joinable())
            worker.join();
        if (plan)
            fftwf_destroy_plan(plan);
    }
    QJsonObject analyze(qint64 time) {
        for (int i = 0; i < window; ++i)
            input[i] = ring[(i + head) % window] * taper[i];
        fftwf_execute(plan);
        auto &c = history[seen % 5];
        c.fill(0);
        float energy = 0, upper = 0;
        for (int j = 0; j < 160; ++j) {
            for (int k = edges[j]; k < edges[j + 1]; ++k)
                c[j] += output[k][0] * output[k][0] + output[k][1] * output[k][1];
            energy += c[j];
            if (edges[j] >= 20) upper += c[j];
        }
        const auto &a = history[(seen + 1) % 5], &b = history[(seen + 3) % 5];
        if (++seen < 5)
            return {};
        const float rms = std::sqrt(energy * 2.f / .375f) / window;
        float scores[4]{};
        // A kick with all its energy below 235 Hz can resemble the
        // attack of a plucked note. Require evidence of upper partials.
        if (rms > .0005f && upper > energy * .002f)
            model->predict(a, b, c, scores);
        const auto stamp = time - 43; // center of the newest Hann window
        return {{"guitar", parts[0].update(scores[0], scores[2] * std::sqrt(rms * 6), stamp)},
                {"vocals", parts[1].update(scores[1], scores[3] * std::sqrt(rms * 6), stamp)},
                {"cueMs", stamp}};
    }
    void run() {
        quint64 current = 0;
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return stop || !pending.mono.empty(); });
                if (stop)
                    return;
                std::swap(job, pending);
            }
            if (current != job.generation) {
                current = job.generation;
                head = samples = seen = 0;
                parts[0] = parts[1] = {};
                std::fill_n(ring, window, 0.f);
            }
            for (float value : job.mono) {
                ring[head] = value;
                head = (head + 1) % window;
                ++job.first;
                if (++samples < hop)
                    continue;
                samples = 0;
                auto cues = analyze(job.first / 48);
                std::lock_guard lock(mutex);
                if (stop || current != generation)
                    break;
                result = std::move(cues);
                published = job.first / 48;
            }
        }
    }
};

MusicCues::MusicCues() : d(std::make_unique<Impl>()) {}
MusicCues::~MusicCues() = default;

void MusicCues::reset() {
    std::lock_guard lock(d->mutex);
    d->pending = {};
    d->result = {};
    ++d->generation;
}

void MusicCues::submit(const Viz::Block &block) {
    if (!block.frames || !d->worker.joinable())
        return;
    if (block.gap)
        reset();
    std::lock_guard lock(d->mutex);
    auto &job = d->pending;
    if (job.mono.size() + block.frames > 8192) {
        job = {};
        ++d->generation;
        d->result = {};
    }
    if (job.mono.empty())
        job.first = block.first;
    job.generation = d->generation;
    job.mono.reserve(job.mono.size() + block.frames);
    for (int i = 0; i < block.frames; ++i)
        job.mono.push_back(.5f * (block.stereo[2 * i] + block.stereo[2 * i + 1]));
    d->wake.notify_one();
}

QJsonObject MusicCues::latest(qint64 now) const {
    std::lock_guard lock(d->mutex);
    if (!d->worker.joinable())
        return {{"status", "unavailable"}};
    if (d->result.isEmpty())
        return {{"status", "warming"}};
    if (now - d->published > 150)
        return {{"status", "stale"}};
    auto out = d->result;
    out["status"] = "ready";
    return out;
}
