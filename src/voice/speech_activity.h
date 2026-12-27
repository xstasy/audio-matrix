#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

namespace voice {
// One 10 ms RNNoise decision per frame, before the Voice Mic output mute.
// The panel renews the request only while a warning could be shown. A
// stopped panel costs at most another 310 ms of updates. No PCM is shared.
struct SpeechActivity {
    enum Status { NoFrame, Quiet, Speaking };
    static_assert(__atomic_always_lock_free(sizeof(unsigned), nullptr));

    void listen(bool enabled) { __atomic_store_n(&state, enabled ? lease : 0u, __ATOMIC_RELEASE); }

    Status poll() {
        const unsigned previous = __atomic_fetch_or(&state, lease, __ATOMIC_ACQ_REL);
        const unsigned remaining = previous & lease;
        if (!remaining || remaining == lease)
            return NoFrame;
        return previous >> 16 ? Speaking : Quiet;
    }

    void frame(float probability, const float (&samples)[480]) {
        unsigned previous = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
        unsigned remaining = previous & lease;
        if (!remaining)
            return;

        // Reject isolated high scores and silence during RNNoise's hangover.
        // The samples use RNNoise's signed 16-bit scale. Require roughly
        // 80 ms of speech above -60 dBFS and bridge short gaps between words.
        unsigned confidence = (previous >> 8) & 0xff;
        unsigned hold = previous >> 16;
        float energy = 0;
        if (probability >= .75f)
            for (float sample : samples)
                energy += sample * sample;
        if (std::isfinite(energy) && energy >= 480 * 32.f * 32.f)
            confidence = std::min(8u, confidence + 1);
        else
            confidence -= std::min(2u, confidence);
        if (confidence == 8)
            hold = 18;
        else if (hold)
            --hold;

        // A simultaneous stop/reset must win. Dropping a frame is harmless.
        --remaining;
        const unsigned next = remaining ? remaining | (confidence << 8) | (hold << 16) : 0;
        __atomic_compare_exchange_n(&state, &previous, next, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }

  private:
    // One atomic word holds the lease, speech confidence and hold duration
    // in consecutive bytes. Renewing the low five bits also marks a read.
    static constexpr unsigned lease = 31;
    unsigned state = 0;
};

// Separate from the EQ bank so a new panel and an older graph can coexist.
// Open only at plugin construction or when the UI first requests activity.
inline SpeechActivity *speechActivity() {
    static auto *activity = []() -> SpeechActivity * {
        const char *dir = std::getenv("XDG_RUNTIME_DIR");
        if (!dir || !*dir)
            return nullptr;
        int fd = open((std::string(dir) + "/matrix-voice-activity-v1").c_str(),
                      O_CREAT | O_NOFOLLOW | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0)
            return nullptr;
        void *p = ftruncate(fd, sizeof(SpeechActivity))
                      ? MAP_FAILED
                      : mmap(nullptr, sizeof(SpeechActivity), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        return p == MAP_FAILED ? nullptr : static_cast<SpeechActivity *>(p);
    }();
    return activity;
}
} // namespace voice
