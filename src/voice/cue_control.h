#pragma once
#include "cue_processor.h"
#include <cstdlib>
#include <string>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <signal.h>

namespace cues {
// Keep the legacy EQ bank and the LADSPA ports unchanged for deferred upgrades.
// Only audio-matrix settings and model status cross this boundary, never PCM.
struct Control {
    static_assert(__atomic_always_lock_free(sizeof(int), nullptr));
    unsigned sequence, muteSerial;
    int fields[7 + Count], owner, active;
    void publish(const Settings &s) {
        int values[7 + Count] = {s.enabled,      s.buffered,        s.strong,       int(s.model),
                                 int(s.overlap), int(s.background), int(s.selected)};
        for (int i = 0; i < Count; ++i)
            values[7 + i] = s.db[i];
        unsigned before = __atomic_load_n(&sequence, __ATOMIC_SEQ_CST);
        __atomic_store_n(&sequence, before | 1u, __ATOMIC_SEQ_CST);
        for (int i = 0; i < 7 + Count; ++i)
            __atomic_store_n(fields + i, values[i], __ATOMIC_SEQ_CST);
        __atomic_store_n(&sequence, (before | 1u) + 1, __ATOMIC_SEQ_CST);
    }
    // A racing edit is picked up next block. Never spin in the plugin.
    void read(Settings &s, unsigned &seen) const noexcept {
        unsigned seq = __atomic_load_n(&sequence, __ATOMIC_SEQ_CST);
        if ((seq & 1) || seq == seen)
            return;
        int v[7 + Count];
        for (int i = 0; i < 7 + Count; ++i)
            v[i] = __atomic_load_n(fields + i, __ATOMIC_SEQ_CST);
        if (seq != __atomic_load_n(&sequence, __ATOMIC_SEQ_CST))
            return;
        seen = seq;
        s.enabled = v[0];
        s.buffered = v[1];
        s.strong = v[2];
        s.model = Model(v[3]);
        s.overlap = Overlap(v[4]);
        s.background = Filter(v[5]);
        s.selected = v[6];
        for (int i = 0; i < Count; ++i)
            s.db[i] = v[7 + i];
    }
    unsigned mute() const { return __atomic_load_n(&muteSerial, __ATOMIC_ACQUIRE); }
    void notify(bool muted, bool replaced = false) {
        unsigned last = mute();
        if (replaced || bool(last & 1) != muted)
            __atomic_store_n(&muteSerial, ((last + 2) & ~1u) | unsigned(muted), __ATOMIC_RELEASE);
    }
    void attach() {
        status(-1);
        __atomic_store_n(&owner, getpid(), __ATOMIC_RELEASE);
    }
    void detach() {
        int pid = getpid();
        __atomic_compare_exchange_n(&owner, &pid, 0, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }
    void status(int model) { __atomic_store_n(&active, model, __ATOMIC_RELEASE); }
    int model() const {
        int pid = __atomic_load_n(&owner, __ATOMIC_ACQUIRE);
        return pid > 0 && kill(pid, 0) == 0 ? __atomic_load_n(&active, __ATOMIC_ACQUIRE) : -3;
    }
};
inline Control *control() {
    static Control *shared = []() -> Control * {
        auto dir = std::getenv("XDG_RUNTIME_DIR");
        if (!dir || !*dir)
            return nullptr;
        int fd = open((std::string(dir) + "/matrix-vocal-cues-v1").c_str(),
                      O_CREAT | O_NOFOLLOW | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0)
            return nullptr;
        auto ptr = ftruncate(fd, sizeof(Control))
                       ? MAP_FAILED
                       : mmap(nullptr, sizeof(Control), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        return ptr == MAP_FAILED ? nullptr : static_cast<Control *>(ptr);
    }();
    return shared;
}
} // namespace cues
