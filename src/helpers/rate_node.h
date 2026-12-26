#pragma once
#include <atomic>
#include <QString>
struct pw_thread_loop;
struct pw_filter;
struct spa_io_position;

namespace Matrix::Playback {
// A passive follower requests a rate only in the graph containing its output.
// A strict session instead places this node in the audio path, initially closed.
class RateNode {
  public:
    RateNode(const QString &name, int rate, int bits = 0);
    ~RateNode();
    RateNode(const RateNode &) = delete;
    RateNode &operator=(const RateNode &) = delete;
    const int rate, bits;
    std::atomic<int> observed{0};
    std::atomic<bool> open{false}, incompatible{false};
    static bool fits(const float *samples, unsigned count, int precision);

  private:
    pw_thread_loop *loop = nullptr;
    pw_filter *filter = nullptr;
    void *inputs[2]{}, *outputs[2]{};
    static void process(void *data, spa_io_position *position);
    void close();
};
} // namespace Matrix::Playback
