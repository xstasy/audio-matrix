#pragma once
#include "cue_profile.h"
#include "participant_profile.h"
#include <QSettings>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>

namespace chat {
inline QString key(int output) {
    constexpr const char *routes[]{"bus_chat_maxwell_in", "bus_chat_spdif_in", "bus_chat_stream_in"};
    return QString::fromLatin1(routes[output]) + "/chat/effects";
}
// Chat has no caller ID or external inserts. Import only its built-in controls.
inline QJsonObject profile(QByteArray data) {
    auto saved = QJsonDocument::fromJson(data).object();
    auto p = ParticipantProfile::defaults();
    for (auto name :
         {"denoise", "gate", "gateDb", "compressor", "threshold", "ratio", "limiter", "ceiling", "vocalCues"})
        if (saved.contains(name))
            p[name] = saved.value(name);
    return ParticipantProfile::valid(p) ? p : ParticipantProfile::defaults();
}
inline bool enabled(const QJsonObject &p) {
    return p["denoise"] != "off" || p["vocalCues"]["enabled"].toBool() || p["gate"].toBool() ||
           p["compressor"].toBool() || p["limiter"].toBool();
}
struct Status {
    unsigned changed;
    int pid, model, warning;
    void notify() { __atomic_add_fetch(&changed, 1, __ATOMIC_RELEASE); }
    unsigned version() const { return __atomic_load_n(&changed, __ATOMIC_ACQUIRE); }
    void report(int active, int error) {
        __atomic_store_n(&model, active, __ATOMIC_RELEASE);
        __atomic_store_n(&warning, error, __ATOMIC_RELEASE);
        __atomic_store_n(&pid, getpid(), __ATOMIC_RELEASE);
    }
    int active() const {
        auto host = __atomic_load_n(&pid, __ATOMIC_ACQUIRE);
        return host > 0 && kill(host, 0) == 0 ? __atomic_load_n(&model, __ATOMIC_ACQUIRE) : -3;
    }
    int error() const { return __atomic_load_n(&warning, __ATOMIC_ACQUIRE); }
};
inline Status *status(int output) {
    static auto shared = []() -> Status * {
        auto dir = std::getenv("XDG_RUNTIME_DIR");
        if (!dir || !*dir)
            return nullptr;
        int fd = open((std::string(dir) + "/matrix-chat-effects-v1").c_str(),
                      O_CREAT | O_NOFOLLOW | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0)
            return nullptr;
        constexpr size_t size = 3 * sizeof(Status);
        auto mem =
            ftruncate(fd, size) ? MAP_FAILED : mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        return mem == MAP_FAILED ? nullptr : static_cast<Status *>(mem);
    }();
    return shared ? shared + output : nullptr;
}
} // namespace chat
