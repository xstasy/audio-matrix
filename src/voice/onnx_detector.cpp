#include "onnx_detector.h"
#include "onnx_bundle.h"
#include "onnxruntime_c_api.h"
#include <cmath>
#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <openssl/sha.h>
#include <vector>

namespace cues {
namespace {
bool verified(const bundle::File &f) {
    auto path = bundle::directory() / f.name;
    struct stat info{};
    if (lstat(path.c_str(), &info) || !S_ISREG(info.st_mode) || info.st_size != off_t(f.size))
        return false;
    std::vector<unsigned char> data(f.size);
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char *>(data.data()), data.size()))
        return false;
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (!SHA256(data.data(), data.size(), hash))
        return false;
    constexpr char hex[] = "0123456789abcdef";
    size_t n = 0;
    for (auto b : hash)
        if (hex[b >> 4] != f.sha256[n++] || hex[b & 15] != f.sha256[n++])
            return false;
    return true;
}
} // namespace
struct OnnxDetector::Impl {
    void *library = nullptr;
    const OrtApi *api = nullptr;
    OrtEnv *env = nullptr;
    OrtSessionOptions *options = nullptr;
    OrtSession *session = nullptr;
    OrtMemoryInfo *memory = nullptr;
    OrtValue *inputs[3]{};
    float mel[160]{}, hidden[2 * 224]{}, cache[208 * 124]{};
    bool valid = false;
    bool ok(OrtStatus *error) {
        if (!error)
            return true;
        std::fprintf(stderr, "Vocal Cues: %s\n", api->GetErrorMessage(error));
        api->ReleaseStatus(error);
        return false;
    }
    template <size_t N> bool tensor(float (&data)[N], std::array<int64_t, 3> shape, int index) {
        return ok(api->CreateTensorWithDataAsOrtValue(memory, data, sizeof(data), shape.data(), shape.size(),
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputs[index]));
    }
    explicit Impl(Model model) {
        if (!bundle::revision())
            return;
        for (auto &f : bundle::files)
            if (!verified(f))
                return;
        auto path = bundle::directory();
        library = dlopen((path / bundle::files[2].name).c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!library)
            return;
        auto base = reinterpret_cast<decltype(&OrtGetApiBase)>(dlsym(library, "OrtGetApiBase"));
        if (!base || !(api = base()->GetApi(ORT_API_VERSION)))
            return;
        auto file = path / bundle::files[model == Model::Int8 ? 0 : 1].name;
        valid = ok(api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "Vocal Cues", &env)) &&
                ok(api->CreateSessionOptions(&options)) && ok(api->SetIntraOpNumThreads(options, 1)) &&
                ok(api->SetInterOpNumThreads(options, 1)) &&
                ok(api->CreateSession(env, file.c_str(), options, &session)) &&
                ok(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory)) &&
                tensor(mel, {1, 2, 80}, 0) && tensor(hidden, {2, 1, 224}, 1) && tensor(cache, {1, 208, 124}, 2);
    }
    ~Impl() {
        if (api) {
            for (auto p : inputs)
                if (p)
                    api->ReleaseValue(p);
            if (memory)
                api->ReleaseMemoryInfo(memory);
            if (session)
                api->ReleaseSession(session);
            if (options)
                api->ReleaseSessionOptions(options);
            if (env)
                api->ReleaseEnv(env);
        }
        if (library)
            dlclose(library);
    }
    bool run(Scores &out) {
        constexpr const char *in[] = {"mel_chunk", "h_in", "conv_cache_in"};
        constexpr const char *names[] = {"cue_logits", "aux_logits", "h_out", "conv_cache_out"};
        OrtValue *values[4]{};
        valid = ok(api->Run(session, nullptr, in, inputs, 3, names, 4, values));
        void *data[4]{};
        for (int i = 0; valid && i < 4; ++i)
            valid = ok(api->GetTensorMutableData(values[i], &data[i]));
        if (valid) {
            auto sigmoid = [](float x) { return 1.f / (1.f + std::exp(-x)); };
            for (int i = 0; i < Count; ++i)
                out.cue[i] = sigmoid(static_cast<float *>(data[0])[i]);
            out.speech = sigmoid(static_cast<float *>(data[1])[1]);
            std::memcpy(hidden, data[2], sizeof(hidden));
            std::memcpy(cache, data[3], sizeof(cache));
        }
        for (auto p : values)
            if (p)
                api->ReleaseValue(p);
        return valid;
    }
};
OnnxDetector::OnnxDetector(Model model) : impl(std::make_unique<Impl>(model)) {
    Scores warm;
    if (impl->valid)
        impl->run(warm);
    reset();
}
OnnxDetector::~OnnxDetector() = default;
bool OnnxDetector::ready() const {
    return impl->valid;
}
void OnnxDetector::reset() {
    std::fill_n(impl->hidden, std::size(impl->hidden), 0.f);
    std::fill_n(impl->cache, std::size(impl->cache), 0.f);
}
bool OnnxDetector::predict(const float *mel, Scores &out) {
    std::copy_n(mel, 160, impl->mel);
    return ready() && impl->run(out);
}
} // namespace cues
