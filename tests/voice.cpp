#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/eq_presets.h"
#include "../src/voice/dynamics.h"
#include "../src/voice/ladspa_abi.h"
#include "../src/voice/speech_activity.h"
#include "../src/voice/voice_gate.h"
#include "../src/voice/cue_control.h"
#include <QFile>
#include <QLibrary>
#include <QTemporaryDir>
#include <cassert>
#include <lv2/core/lv2.h>
#include <random>
#include <vector>

namespace {
constexpr int rate = 48000;
using Samples = std::vector<float>;
struct Mic {
    const LV2_Descriptor *d;
    LV2_Handle handle;
    float controls[9] = {0, 0, -40, 0, -18, 3, 0, -1, 1};

    Mic(const LV2_Descriptor *plugin, const QString &path) : d(plugin) {
        handle = d->instantiate(d, rate, path.toUtf8().constData(), nullptr);
        assert(handle);
        for (unsigned i = 0; i < std::size(controls); ++i)
            d->connect_port(handle, i + 2, controls + i);
    }
    ~Mic() { d->cleanup(handle); }
    Samples run(Samples in) {
        Samples out(in.size());
        // Exercise arbitrary graph block sizes across 480-sample RNNoise frames.
        for (size_t i = 0; i < in.size(); i += 256) {
            d->connect_port(handle, 0, in.data() + i);
            d->connect_port(handle, 1, out.data() + i);
            d->run(handle, std::min<size_t>(256, in.size() - i));
        }
        for (float v : out)
            assert(std::isfinite(v));
        return out;
    }
};

// Compare the actual impulse response against the graph and reference line,
// including between handles. Reference gains exclude the independent preamp.
void checkResponse(Mic &mic, const eq::Curve &c, std::initializer_list<std::pair<double, double>> reference) {
    eq::publish(eq::VoiceMic, c);
    mic.run(Samples(eq::Processor::fadeSamples));
    Samples pulse(16384);
    pulse[0] = .125f;
    const auto output = mic.run(pulse);
    auto measured = [&](double hz) {
        auto step = std::polar(1., -2 * M_PI * hz / rate);
        std::complex<double> z = 1, sum = 0;
        for (double sample : output) {
            sum += sample * z;
            z *= step;
        }
        return 20 * std::log10(std::abs(sum) / pulse.front());
    };
    for (auto [hz, expected] : reference)
        assert(std::abs(measured(hz) - c.db - expected) < .2);
    for (double hz = 20; hz <= 20000; hz *= 1.04) {
        double graph = c.db;
        for (int i = 0; i < c.count; ++i)
            graph += eq::Filter(c.b[i]).response(hz);
        assert(graph <= 0 && std::abs(measured(hz) - graph) < .001);
    }
}

void switchPresets(Mic &mic) {
    // With the limiter off, switching from a bass boost to a deep cut used
    // to carry the old filter state into unrelated bands and overshoot 1.4.
    Samples tone(rate / 5);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = std::sin(2 * M_PI * 125 * i / rate + .5);
    eq::publish(eq::VoiceMic, eq::recommended());
    const auto warm = mic.run(tone);
    eq::publish(eq::VoiceMic, eq::walkieTalkie());
    const auto radio = mic.run(tone);
    assert(std::abs(warm.back() - radio.front()) < .02f);
    for (float x : radio)
        assert(std::abs(x) < 1);
    for (size_t i = tone.size() / 2; i < tone.size(); ++i)
        assert(std::abs(radio[i]) < .03f);
}

void dynamics() {
    voice::Gate gate;
    for (int i = 0; i < 9600; ++i)
        assert(gate.process(.007f, .01f) == 0);
    for (int i = 0; i < 480; ++i)
        gate.process(.02f, .01f);
    // Below open but above close: do not lose the end of a quiet word.
    for (int i = 0; i < 9600; ++i)
        assert(gate.process(.007f, .01f) > .0069f);
    for (int i = 0; i < 48000; ++i)
        gate.process(.001f, .01f);
    assert(gate.gain < .0001f);
    voice::Compressor comp;
    for (int i = 0; i < rate; ++i)
        comp.process(.5f * std::sin(2 * M_PI * i / 48), -18, 2.f / 3);
    assert(std::abs(20 * std::log10(comp.gain) + 8) < .1);
    for (int i = 0; i < rate; ++i)
        comp.process(0, -18, 2.f / 3);
    assert(comp.gain > .999f);
}

void mutedSpeech() {
    using Activity = voice::SpeechActivity;
    Activity activity;
    float voice[480], silence[480]{};
    std::fill_n(voice, 480, 500.f);
    const auto run = [&](float confidence, int frames) {
        for (int i = 0; i < frames; ++i)
            activity.frame(confidence, voice);
        return activity.poll();
    };
    assert(run(.99f, 10) == Activity::NoFrame);
    activity.listen(true);
    assert(run(.05f, 20) == Activity::Quiet); // loud, non-speech sound
    for (int i = 0; i < 20; ++i)
        activity.frame(.99f, silence);
    assert(activity.poll() == Activity::Quiet);
    assert(run(.95f, 4) == Activity::Quiet); // brief transient
    assert(run(.95f, 6) == Activity::Speaking);
    assert(run(.1f, 6) == Activity::Speaking); // gap between syllables
    assert(run(.1f, 20) == Activity::Quiet);
    assert(run(.99f, 10) == Activity::Speaking);
    assert(run(.99f, 50) == Activity::NoFrame); // panel stopped renewing
    assert(run(.99f, 3) == Activity::Quiet);
    activity.listen(false);
    assert(run(.99f, 20) == Activity::NoFrame);
}

void voiceGateTiming() {
    voice::VoiceGate strict;
    const float maximum = voice::VoiceGate::threshold(99);
    assert(maximum == .99f && voice::VoiceGate::threshold(100) == maximum);
    strict.frame(.98f, maximum);
    assert(strict.process(1, true, false) == 0);
    strict.frame(.991f, maximum);
    assert(strict.process(1, true, false) > 0);

    voice::VoiceGate gate;
    gate.frame(.95f, .95f);
    assert(gate.process(1, true, 0) == 0);
    gate.frame(.951f, .95f);
    auto advance = [&](bool enabled, bool deep, float from, float to) {
        float last = from;
        for (int i = 0; i < 480; ++i) {
            const float gain = gate.process(1, enabled, deep);
            assert(std::abs(gain - last) < .011f);
            last = gain;
        }
        assert(last == to);
    };
    advance(true, false, 0, 1);
    for (int i = 0; i < 20; ++i) {
        gate.frame(.5f, .95f);
        advance(true, false, 1, 1);
    }
    gate.frame(.5f, .95f);
    advance(true, false, 1, 0);
    advance(false, false, 0, 1);
    advance(true, false, 1, 0);
    // Lowering the threshold passes the same score. DeepFilterNet opens
    // immediately and gets two extra frames for the buffered word ending.
    gate.frame(.5f, .45f);
    advance(true, true, 0, 1);
    for (int i = 0; i < 22; ++i) {
        gate.frame(0, .45f);
        advance(true, true, 1, 1);
    }
    gate.frame(0, .45f);
    advance(true, true, 1, 0);
}

void voiceGateAudio(const LV2_Descriptor *plugin, const QString &path, const char *fixture) {
    QFile file(QString::fromLocal8Bit(fixture));
    assert(file.open(QIODevice::ReadOnly));
    const auto pcm = file.readAll();
    assert(pcm.size() > rate * 2);
    Samples input(rate);
    std::mt19937 random(42);
    for (float &x : input)
        x = (float(random()) / random.max() - .5f) * .12f;
    // Follow a second of loud background noise with the spoken ALSA sample.
    for (qsizetype i = 0; i + 1 < pcm.size(); i += 2)
        input.push_back(qint16(uchar(pcm[i]) | uchar(pcm[i + 1]) << 8) / 32768.f);

    Mic mic(plugin, path);
    float enabled = 1, threshold = 95;
    plugin->connect_port(mic.handle, 11, &enabled);
    plugin->connect_port(mic.handle, 12, &threshold);
    for (float mix : {0.f, .5f, 1.f, 0.f}) {
        mic.controls[0] = mix;
        const auto out = mic.run(input);
        assert(std::all_of(out.begin() + rate / 2, out.begin() + rate, [](float x) { return x == 0; }));
        const auto begin = out.begin() + rate + rate / 8;
        assert(std::any_of(begin, begin + rate / 10, [](float x) { return std::abs(x) > .01f; }));
        if (!mix)
            assert(std::equal(begin, begin + rate / 10, input.begin() + rate + rate / 8 - 960));
    }
    enabled = 0;
    const auto out = mic.run(input);
    assert(std::equal(out.begin() + 480, out.end(), input.begin() + 480));
}

void checkLadspa(QLibrary &library) {
    auto descriptor =
        reinterpret_cast<const ladspa::Descriptor *(*)(unsigned long)>(library.resolve("ladspa_descriptor"));
    assert(descriptor);
    auto plugin = descriptor(0);
    assert(plugin->count == 13 && QString::fromLatin1(plugin->names[10]) == "volume");
    assert(QString::fromLatin1(plugin->names[11]) == "vad");
    assert(QString::fromLatin1(plugin->names[12]) == "vadThreshold");
    assert(plugin->hints[12].upper == 99);
    auto handle = plugin->create(plugin, rate);
    assert(handle);
    float values[] = {.9f, 0, 0, 0, -40, 0, -18, 3, 1, -1, 1.33f};
    for (unsigned i = 0; i < std::size(values); ++i)
        plugin->connect(handle, i, values + i);
    plugin->run(handle, 1);
    assert(std::abs(values[1] - voice::amplitude(-1)) < .00001f);
    values[8] = 0;
    plugin->run(handle, 1);
    assert(std::abs(values[1] - .9f * 1.33f) < .00001f);
    values[0] = .1f;
    values[8] = 1;
    plugin->run(handle, 1);
    assert(std::abs(values[1] - .133f) < .00001f);
    // Hosts using only the old ports retain the original sound. Connecting
    // the switch alone uses the default threshold, including at startup.
    float enabled = 1;
    plugin->connect(handle, 11, &enabled);
    for (int i = 0; i < 300; ++i)
        plugin->run(handle, 1);
    assert(values[1] == 0);
    plugin->destroy(handle);
}
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir dir;
    assert(argc == 3 && dir.isValid() && qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8()));
    assert(qputenv("AUDIO_MATRIX_DEEP_PATH", dir.filePath("missing.so").toUtf8()));
    QLibrary library(QString::fromLocal8Bit(argv[1]));
    auto descriptor = reinterpret_cast<LV2_Descriptor_Function>(library.resolve("lv2_descriptor"));
    assert(descriptor);
    dynamics();
    voiceGateTiming();
    mutedSpeech();
    eq::publish(eq::VoiceMic, eq::flat());
    checkLadspa(library);
    voiceGateAudio(descriptor(0), dir.path(), argv[2]);
    auto control = cues::control();
    assert(control);
    // Strong is the fully filtered reference. Light must reinforce that
    // same impulse, never play the original a frame before or after it.
    Samples pulse(5760);
    pulse[0] = .5f;
    auto peak = [](const Samples &s) { return int(std::max_element(s.begin(), s.end()) - s.begin()); };
    auto response = [&](float mix) {
        Mic test(descriptor(0), dir.path());
        test.controls[0] = mix;
        return test.run(pulse);
    };
    const int delay = peak(response(1));
    assert(delay == 960 || delay == 1440);
    auto checkLight = [&](const Samples &s, int expected) {
        assert(peak(s) == expected);
        assert(s[expected] > .05f);
        assert(std::abs(s[expected - 480]) < .001f);
        assert(std::abs(s[expected + 480]) < .001f);
    };
    checkLight(response(.5f), delay);
    for (auto background : {cues::Filter::Off, cues::Filter::Rnnoise}) {
        cues::Settings config;
        config.enabled = true;
        config.background = background;
        config.selected = 0;
        if (background == cues::Filter::Rnnoise) {
            control->publish(config);
            checkLight(response(0), delay);
        }
        config.buffered = true;
        control->publish(config);
        Mic test(descriptor(0), dir.path());
        auto out = test.run(pulse);
        if (background == cues::Filter::Off)
            assert(peak(out) == config.extraMs() * 48);
        else
            checkLight(out, config.extraMs() * 48 + delay);
        test.run(Samples(4000, .5f));
        control->notify(true);
        control->notify(false);
        for (float value : test.run(Samples(2800))) assert(value == 0);
    }
    control->publish({});
    Mic mic(descriptor(0), dir.path());
    checkResponse(mic, eq::recommended(),
                  {{25, -8.44},
                   {40, -2.07},
                   {50, 0},
                   {100, 4.42},
                   {140, 5.39},
                   {200, 4.6},
                   {300, 2.63},
                   {500, .62},
                   {1000, -.81},
                   {1350, -.96},
                   {2000, -.89},
                   {6000, .4},
                   {16000, .03}});
    checkResponse(mic, eq::walkieTalkie(),
                  {{20, -13.69},
                   {300, -12.04},
                   {400, -4.33},
                   {500, .68},
                   {800, 7.21},
                   {1000, 8.96},
                   {1500, 9.94},
                   {2000, 9.58},
                   {4000, 3.42},
                   {5000, -.51},
                   {8000, -9.32},
                   {8600, -9.58},
                   {13000, -7.25},
                   {16000, -8.63},
                   {20000, -11.99}});
    switchPresets(mic);
    eq::publish(eq::VoiceMic, eq::flat());
    mic.run(Samples(eq::Processor::fadeSamples));
    mic.controls[6] = 1;
    mic.controls[8] = 1.33f;
    assert(std::abs(mic.run({.1f})[0] - .133f) < 1e-6f);
    for (float fader : {1.f, 1.33f, .5f, 0.f, 1.33f}) {
        mic.controls[8] = fader;
        for (auto x : mic.run({1.1f, -2.f, .25f, 1.f}))
            assert(std::abs(x) <= voice::amplitude(-1) && (fader || x == 0));
    }
    // DeepFilterNet unavailable: both suppression levels must keep working.
    __atomic_store_n(&eq::shared()->deep, 1, __ATOMIC_RELEASE);
    mic.controls[1] = mic.controls[3] = 1;
    Samples signal(12345);
    for (size_t i = 0; i < signal.size(); ++i)
        signal[i] = .35f * std::sin(i * .025);
    for (float mix : {.5f, 1.f, .5f, 0.f}) {
        mic.controls[0] = mix;
        for (float x : mic.run(signal))
            assert(std::abs(x) <= voice::amplitude(-1));
    }
}
