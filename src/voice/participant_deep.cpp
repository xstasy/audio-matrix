#include "participant_deep.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <csignal>
#include <fcntl.h>
#include <sys/prctl.h>

namespace {
QString pluginPath() {
    return qEnvironmentVariable("AUDIO_MATRIX_DEEP_PATH", QCoreApplication::applicationDirPath() + "/deep.so");
}
}

// The optional LADSPA library may abort from its own inference thread.
// Keep it out of the PipeWire worker, which retains the caller's gain,
// mute, EQ and external inserts while RNNoise covers any missed blocks.
int ParticipantDeep::serve() {
    const auto parent = getppid();
    if (parent <= 1 || prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent)
        return 1;
    // Reserve the binary reply pipe before loading any third-party code.
    const int fd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    if (fd < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
        return 1;
    auto *out = fdopen(fd, "wb");
    if (!out)
        return 1;
    DeepLibrary library(pluginPath().toLocal8Bit().constData(), true);
    DeepHandle engine(library);
    if (!engine.h || fputc('R', out) == EOF || fflush(out))
        return 2;
    Block in{}, result{};
    while (fread(&in, sizeof(in), 1, stdin) == 1) {
        engine.stereo(in.audio, result.audio);
        if (fwrite(&result, sizeof(result), 1, out) != 1 || fflush(out))
            return 3;
    }
    return 0;
}

ParticipantDeep::ParticipantDeep() : worker([this] { supervise(); }) {}
ParticipantDeep::~ParticipantDeep() {
    stop = true;
    wake.post();
    worker.join();
}

void ParticipantDeep::frame(const float *left, const float *right) {
    // The audio callback can be paused over an entire retry. Never
    // reuse output or the warmup count from the previous process.
    if (fresh.exchange(false))
        warm = 0;
    const auto i = write.load();
    const auto completed = done.load();
    valid = running && completed == i && completed != next && warm >= 10;
    if (valid)
        last = output[(completed - 1) % 8];
    next = completed;
    if (!running) {
        warm = 0;
        return;
    }
    if (i - completed >= 8)
        return;
    auto &block = input[i % 8];
    for (int j = 0; j < 480; ++j) {
        block.audio[0][j] = left[j] / 32768.f;
        block.audio[1][j] = right[j] / 32768.f;
    }
    if (warm < 10)
        ++warm;
    write.store(i + 1);
    wake.post();
}

void ParticipantDeep::supervise() {
    if (!wake.valid)
        return;
    // A plugin being installed/replaced can appear after the call starts.
    // Limit retries for a broken library, then wait for a replacement.
    struct stat previous{};
    int failures = 0;
    auto path = pluginPath().toLocal8Bit();
    while (!stop) {
        struct stat info{};
        if (!stat(path.constData(), &info) && S_ISREG(info.st_mode)) {
            if (info.st_ino != previous.st_ino || info.st_dev != previous.st_dev ||
                info.st_mtim.tv_sec != previous.st_mtim.tv_sec || info.st_mtim.tv_nsec != previous.st_mtim.tv_nsec) {
                previous = info;
                failures = 0;
            }
            if (failures < 3) {
                ++failures;
                session();
                running = false;
            }
        }
        // Discard notifications queued for a failed child before retrying.
        while (!stop && wake.wait(500)) {
        }
    }
}

void ParticipantDeep::session() {
    QProcess child;
    child.setStandardErrorFile(QProcess::nullDevice());
    // The Chat bus shares the isolated stereo worker with individual callers.
    const auto program = QCoreApplication::applicationName() == "audio-matrix-helper"
                             ? QCoreApplication::applicationDirPath() + "/audio-matrix-participant"
                             : QCoreApplication::applicationFilePath();
    child.start(program, {"--caller-denoiser"});
    auto receive = [&](char *dst, qint64 size, int timeout) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (!stop && size && elapsed.elapsed() < timeout) {
            if (!child.bytesAvailable() && !child.waitForReadyRead(25)) {
                if (child.state() == QProcess::NotRunning)
                    break;
                continue;
            }
            const auto n = child.read(dst, size);
            if (n <= 0)
                break;
            dst += n;
            size -= n;
        }
        return size == 0;
    };
    char ready;
    if (receive(&ready, 1, 5000) && ready == 'R') {
        done.store(write.load());
        fresh = true;
        running = true;
        while (!stop) {
            // Check for a child that exited while playback was paused.
            if (!wake.wait(50)) {
                if (child.waitForFinished(0))
                    break;
                continue;
            }
            auto i = done.load();
            if (stop || i == write)
                continue;
            auto &result = output[i % 8];
            if (child.write(reinterpret_cast<const char *>(&input[i % 8]), sizeof(Block)) != sizeof(Block) ||
                !receive(reinterpret_cast<char *>(&result), sizeof(Block), 500))
                break;
            bool finite = true;
            for (const auto &channel : result.audio)
                for (float x : channel)
                    finite &= std::isfinite(x);
            if (!finite)
                break;
            done.store(i + 1);
        }
    }
    running = false;
    if (child.state() != QProcess::NotRunning) {
        child.kill();
        child.waitForFinished(500);
    }
}
