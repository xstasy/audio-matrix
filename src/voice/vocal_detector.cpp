#include "vocal_detector.h"
#include "onnx_detector.h"
#include "vocal_cues.h"
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <fcntl.h>
#include <openssl/sha.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cues {
static_assert(VC_N_CLASSES == Count && VC_CHUNK_SAMPLES == Frame{}.size() && VC_LOOKAHEAD == 2);
namespace {
namespace fs = std::filesystem;
fs::path modelDirectory() {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void *>(&modelDirectory), &info) || !info.dli_fname)
        return {};
    const auto dir = fs::path(info.dli_fname).parent_path();
    // Build tree, installed participant helper, and installed voice.so respectively.
    for (auto &path : {dir / "vocal-cues", dir / "../share/audio-matrix/vocal-cues",
                       dir / "../../share/audio-matrix/vocal-cues", dir / "../../third_party/vocal-cues"}) {
        std::error_code ec;
        if (fs::is_directory(path, ec))
            return path;
    }
    return {};
}

struct Weights {
    vc_weights_t weights{};
    void *data = MAP_FAILED;
    size_t size;
    bool valid = false;
    Weights(const char *file, size_t bytes, const char *digest) : size(bytes) {
        auto dir = modelDirectory();
        if (dir.empty())
            return;
        int fd = open((dir / file).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            return;
        struct stat st{};
        if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == off_t(size))
            data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (data == MAP_FAILED)
            return;
        unsigned char hash[SHA256_DIGEST_LENGTH];
        if (!SHA256(static_cast<unsigned char *>(data), size, hash))
            return;
        const char hex[] = "0123456789abcdef";
        std::string actual;
        for (auto b : hash) {
            actual += hex[b >> 4];
            actual += hex[b & 15];
        }
        valid = actual == digest && vc_weights_init(&weights, data, size) == 0;
    }
    ~Weights() {
        if (data != MAP_FAILED)
            munmap(data, size);
    }
};

const Weights &weights(Model model) {
    if (model == Model::Q4) {
        static const Weights q4("q4.vcbin", 878848,
                                "4c3fe2df3134ef984a19264aed110ec510795a0619af7deb716807c4d0222ebe");
        return q4;
    }
    static const Weights q8("q8.vcbin", 2076992,
                            "d826c1bd56e2177bc29597460f17cf7ee410c1f477518025b5518716e4356cfc");
    return q8;
}
} // namespace

struct Detector::Impl {
    std::unique_ptr<OnnxDetector> onnx;
    std::unique_ptr<vc_stream_t, decltype(&std::free)> stream{nullptr, std::free};
    explicit Impl(Model model) {
        auto &w = weights(model);
        if (!w.valid)
            return;
        void *storage = nullptr;
        if (posix_memalign(&storage, 16, vc_stream_size(&w.weights)))
            return;
        stream.reset(static_cast<vc_stream_t *>(storage));
        if (vc_stream_init(stream.get(), &w.weights, nullptr))
            stream.reset();
        if (stream && optional(model))
            onnx = std::make_unique<OnnxDetector>(model);
    }
};
Detector::Detector(Model model) : impl(std::make_unique<Impl>(model)) {}
Detector::~Detector() = default;
bool Detector::ready() const {
    return impl->stream && (!impl->onnx || impl->onnx->ready());
}
void Detector::reset() {
    if (impl->onnx)
        impl->onnx->reset();
    if (ready())
        vc_stream_reset(impl->stream.get());
}
Scores Detector::predict(const Frame &frame) {
    Scores result;
    if (ready() && impl->onnx) {
        float mel[160];
        vc_stream_extract_mel(impl->stream.get(), frame.data(), mel);
        impl->onnx->predict(mel, result);
    } else if (ready())
        vc_stream_step_pcm(impl->stream.get(), frame.data(), result.cue.data(), &result.speech);
    return result;
}
} // namespace cues
