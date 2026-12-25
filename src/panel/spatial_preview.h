#pragma once

#include "../spatial.h"
#include <QByteArray>
#include <QObject>
#include <array>
#include <memory>

struct OutputDevices;

namespace spatial {
enum class TestSound { Speaker, Rotate, Stereo, Surround };

namespace preview {
using Frame = std::array<float, 8>;
QByteArray target(int route, const OutputDevices &devices);

// A self-contained source and renderer. No live route, shared slot, or EQ is
// involved, including when comparing the two mixes of the same scene.
class Example {
    QByteArray voice;
    unsigned seed = 1291, frame = 0;
    float low[8]{}, drops[8]{}, sole = 0, mix = 0;
    int selected = 0;
    TestSound sound = TestSound::Speaker;
    Renderer renderer;
    Slot next{};

    float noise();
    Frame scene();

  public:
    Example();
    bool hasVoice() const { return !voice.isEmpty(); }
    void configure(TestSound sound, int selected, const Kernel &kernel);
    Frame input();
    void render(float *stereo, int count, Frame &peak);
};
} // namespace preview

class Preview : public QObject {
    struct Playback;
    std::shared_ptr<Playback> playback;

  public:
    explicit Preview(QObject *parent = nullptr);
    ~Preview() override;
    void start(int route, TestSound sound, int selected, const Kernel &kernel);
    void updateKernel(const Kernel &kernel, int selected);
    void stop();
    bool active() const;
    std::array<float, 8> takePeaks();
    QString error() const;
};
} // namespace spatial
