#include "llama.h"
#include "whisper.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <jni.h>
#endif

namespace {
using Clock = std::chrono::steady_clock;
struct Job {
    std::atomic<bool> canceled{false};
    Clock::time_point deadline = Clock::now() + std::chrono::seconds(45);
    static bool abort(void* opaque) {
        auto* job = static_cast<Job*>(opaque);
        return job->canceled.load() || Clock::now() > job->deadline;
    }
};
constexpr int threads = 3;

std::string transcribe(Job& job, const char* path, const short* data, int size) {
    auto settings = whisper_context_default_params();
    settings.use_gpu = false;
    std::unique_ptr<whisper_context, decltype(&whisper_free)> model(
        whisper_init_from_file_with_params(path, settings), whisper_free);
    if (!model || Job::abort(&job)) return {};
    std::vector<float> pcm(std::max(size, 17600));
    for (int i = 0; i < size; ++i) pcm[i] = data[i] / 32768.f;
    auto p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    p.n_threads = threads;
    p.language = "es";
    p.no_context = p.no_timestamps = p.single_segment = true;
    p.print_progress = p.print_realtime = p.print_timestamps = p.print_special = false;
    p.audio_ctx = std::min(1500, std::max(384, (size / 320 + 160 + 31) / 32 * 32));
    p.temperature_inc = 0;
    p.greedy.best_of = 1;
    p.suppress_nst = true;
    p.max_tokens = 72;
    p.abort_callback = Job::abort;
    p.abort_callback_user_data = &job;
    if (whisper_full(model.get(), p, pcm.data(), int(pcm.size())) != 0 || Job::abort(&job)) return {};
    std::string text;
    for (int i = 0; i < whisper_full_n_segments(model.get()); ++i)
        if (whisper_full_get_segment_no_speech_prob(model.get(), i) < .75f)
            text += whisper_full_get_segment_text(model.get(), i);
    return text;
}

std::string compose(Job& job, const char* path, const std::string& speech, const std::string& previous) {
    if (speech.empty() || speech.size() > 512 || speech.find("<|") != std::string::npos) return {};
    static std::once_flag once;
    std::call_once(once, [] { llama_backend_init(); });
    auto mp = llama_model_default_params();
    mp.n_gpu_layers = 0;
    mp.use_mmap = true;
    mp.progress_callback = [](float, void* job) { return !Job::abort(job); };
    mp.progress_callback_user_data = &job;
    std::unique_ptr<llama_model, decltype(&llama_model_free)> model(
        llama_model_load_from_file(path, mp), llama_model_free);
    if (!model || Job::abort(&job)) return {};
    auto cp = llama_context_default_params();
    cp.n_ctx = 768;
    cp.n_batch = 384;
    cp.n_threads = cp.n_threads_batch = threads;
    cp.abort_callback = Job::abort;
    cp.abort_callback_data = &job;
    std::unique_ptr<llama_context, decltype(&llama_free)> ctx(
        llama_init_from_model(model.get(), cp), llama_free);
    if (!ctx) return {};
    const auto* vocab = llama_model_get_vocab(model.get());
    const bool follow = speech.find("más ") != std::string::npos ||
                        speech.find("menos ") != std::string::npos ||
                        speech.find("igual") != std::string::npos ||
                        speech.find("mismo") != std::string::npos;
    const std::string prompt =
        "<|im_start|>system\nClassify the Spanish lighting request. Output JSON only. "
        "Choose scene: forest, ocean, fire, magic, sunset, sunrise, galaxy, aurora, neon, horror, cinema, "
        "romance, party, sleep, reading, work, winter, rain, jazz, colors, edit (refine previous), cancel (unrelated). "
        "Choose mood: warm, cool, dark, bright, soft, vivid, natural. "
        "Choose zone: bedroom, garden, all. Keys: scene, mood, zone."
        "<|im_end|>\n<|im_start|>user\n" +
        (previous.empty() || !follow ? std::string{} : "Previous: " + previous + "\n") +
        "Request: " + speech + " /no_think<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    std::vector<llama_token> tokens(384);
    int count = llama_tokenize(vocab, prompt.data(), int(prompt.size()), tokens.data(), int(tokens.size()), false, true);
    if (count <= 0 || llama_decode(ctx.get(), llama_batch_get_one(tokens.data(), count)) != 0) return {};
    static constexpr const char* grammar = R"(
root ::= "{\"scene\":\"" scene "\",\"mood\":\"" mood "\",\"zone\":\"" zone "\"}"
scene ::= "forest" | "ocean" | "fire" | "magic" | "sunset" | "sunrise" | "galaxy" | "aurora" | "neon" | "horror" | "cinema" | "romance" | "party" | "sleep" | "reading" | "work" | "winter" | "rain" | "jazz" | "colors" | "edit" | "cancel"
mood ::= "warm" | "cool" | "dark" | "bright" | "soft" | "vivid" | "natural"
zone ::= "bedroom" | "garden" | "all"
)";
    std::unique_ptr<llama_sampler, decltype(&llama_sampler_free)> sampler(
        llama_sampler_chain_init(llama_sampler_chain_default_params()), llama_sampler_free);
    auto* constraint = llama_sampler_init_grammar(vocab, grammar, "root");
    if (!constraint) return {};
    llama_sampler_chain_add(sampler.get(), constraint);
    llama_sampler_chain_add(sampler.get(), llama_sampler_init_greedy());
    std::string result;
    for (int i = 0; i < 48 && !Job::abort(&job); i++) {
        llama_token token = llama_sampler_sample(sampler.get(), ctx.get(), -1);
        if (llama_vocab_is_eog(vocab, token)) return result;
        char buf[64];
        int n = llama_token_to_piece(vocab, token, buf, sizeof(buf), 0, false);
        if (n <= 0 || result.size() + n > 80) break;
        result.append(buf, n);
        if (llama_decode(ctx.get(), llama_batch_get_one(&token, 1)) != 0) break;
    }
    return {};
}
}

#ifdef __ANDROID__
#define JNI_METHOD(name) Java_com_matiassantoro_lumosar_SceneVoice_##name
struct Utf {
    JNIEnv* env;
    jstring value;
    const char* chars;
    Utf(JNIEnv* e, jstring v): env(e), value(v), chars(e->GetStringUTFChars(v, nullptr)) {}
    ~Utf() { if (chars) env->ReleaseStringUTFChars(value, chars); }
};
extern "C" JNIEXPORT jlong JNICALL JNI_METHOD(createJob)(JNIEnv*, jclass) {
    return reinterpret_cast<jlong>(new Job());
}
extern "C" JNIEXPORT void JNICALL JNI_METHOD(cancelJob)(JNIEnv*, jclass, jlong ptr) {
    reinterpret_cast<Job*>(ptr)->canceled.store(true);
}
extern "C" JNIEXPORT void JNICALL JNI_METHOD(freeJob)(JNIEnv*, jclass, jlong ptr) {
    delete reinterpret_cast<Job*>(ptr);
}
extern "C" JNIEXPORT jbyteArray JNICALL JNI_METHOD(decode)(JNIEnv* env, jclass, jlong ptr, jstring path,
                                                          jshortArray audio, jint length) {
    try {
        if (length <= 0 || length > env->GetArrayLength(audio)) return nullptr;
        Utf file(env,path);
        std::vector<short> data(length);
        env->GetShortArrayRegion(audio, 0, length, data.data());
        std::string s = transcribe(*reinterpret_cast<Job*>(ptr), file.chars, data.data(), length);
        auto bytes = env->NewByteArray(s.size());
        if (bytes) env->SetByteArrayRegion(bytes, 0, s.size(), reinterpret_cast<const jbyte*>(s.data()));
        return bytes;
    } catch (...) { return nullptr; }
}
extern "C" JNIEXPORT jstring JNICALL JNI_METHOD(interpret)(JNIEnv* env, jclass, jlong ptr, jstring path,
                                                          jstring text, jstring previous) {
    try {
        Utf file(env,path), query(env,text), last(env,previous);
        auto s = compose(*reinterpret_cast<Job*>(ptr), file.chars, query.chars, last.chars);
        return env->NewStringUTF(s.c_str());
    } catch (...) { return nullptr; }
}
#else
// Host smoke test with synthetic 16 kHz mono s16le audio. No lamp commands.
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    int errors = 0;
    std::string previous;
    for (int i = 3; i < argc; i++) {
        Job job;
        std::ifstream input(argv[i], std::ios::binary);
        std::vector<short> samples(16000 * 10);
        input.read((char*)samples.data(), samples.size()*2);
        if (!input.gcount()) return 2;
        auto start = Clock::now();
        auto text = transcribe(job, argv[1], samples.data(), int(input.gcount()/2));
        auto mid = Clock::now();
        auto scene = compose(job, argv[2], text, previous);
        std::printf("%s | %s | %.2f s + %.2f s\n", text.c_str(), scene.c_str(),
            std::chrono::duration<double>(mid-start).count(),
            std::chrono::duration<double>(Clock::now()-mid).count());
        if (scene.empty()) errors++;
        else if (scene != "cancelar") previous = text;
    }
    return errors ? 1 : 0;
}
#endif
