#pragma once
#include <aaudio/AAudio.h>
#include <atomic>

struct StretchAudio {
    AAudioStream* stream = nullptr;
    std::atomic<float> pitch{-1};
    std::atomic<bool> pop{false};
    float phase = 0, level = 0, frequency = 180, burst = 0, popPhase = 0;
    static aaudio_data_callback_result_t render(AAudioStream*, void* context, void* data, int32_t count) {
        auto& self = *static_cast<StretchAudio*>(context);
        self.fill(static_cast<float*>(data), count);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    void fill(float* out, int count) {
        float x = pitch.load();
        if (pop.exchange(false)) {
            burst = 1;
            popPhase = 0;
        }
        for (int i = 0; i < count; i++) {
            level += ((x < 0 ? 0 : .022f + .035f * x) - level) * .002f;
            frequency += ((180 + 430 * x * x) - frequency) * .001f;
            phase += frequency * (tau / 48000);
            if (phase > tau)
                phase -= tau;
            popPhase += (105 + 950 * burst * burst) * (tau / 48000);
            if (popPhase > tau)
                popPhase -= tau;
            out[i] = level * (sinf(phase) + .25f * sinf(phase * 2)) + .14f * burst * sinf(popPhase);
            burst *= .99947f;
            if (burst < .0001f)
                burst = 0;
        }
    }
    StretchAudio() {
        if (!Config::soundEnabled)
            return;
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
            return;
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(builder, 1);
        AAudioStreamBuilder_setSampleRate(builder, 48000);
        AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
        AAudioStreamBuilder_setDataCallback(builder, render, this);
        if (AAudioStreamBuilder_openStream(builder, &stream) == AAUDIO_OK)
            AAudioStream_requestStart(stream);
        AAudioStreamBuilder_delete(builder);
    }
    ~StretchAudio() {
        if (stream)
            AAudioStream_close(stream);
    }
};
