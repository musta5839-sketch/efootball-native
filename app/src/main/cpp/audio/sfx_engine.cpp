
#include <aaudio/AAudio.h>
#include <atomic>
#include <vector>
#include <memory>
#include <mutex>
#include <cmath>
#include <android/log.h>

#define LOG_TAG "AudioEngine"
#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

class AudioEngine {
public:
    struct SoundEffect {
        std::vector<float> samples;
        float volume = 1.0f;
        bool loop = false;
        bool playing = false;
        size_t playPosition = 0;
    };
    
    AudioEngine() = default;
    ~AudioEngine() { stop(); }
    
    bool start(int32_t sampleRate = 48000, int32_t framesPerBurst = 192) {
        std::lock_guard<std::mutex> lock(engineMutex_);
        
        AAudioStreamBuilder* builder = nullptr;
        aaudio_result_t result = AAudio_createStreamBuilder(&builder);
        if (result != AAUDIO_OK) {
            LOGE("Failed to create stream builder: %s", AAudio_convertResultToText(result));
            return false;
        }
        
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_EXCLUSIVE);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(builder, 2);
        AAudioStreamBuilder_setSampleRate(builder, sampleRate);
        AAudioStreamBuilder_setFramesPerDataCallback(builder, framesPerBurst);
        AAudioStreamBuilder_setDataCallback(builder, audioDataCallback, this);
        AAudioStreamBuilder_setErrorCallback(builder, audioErrorCallback, this);
        
        result = AAudioStreamBuilder_openStream(builder, &audioStream_);
        if (result != AAUDIO_OK) {
            LOGE("Failed to open stream: %s", AAudio_convertResultToText(result));
            AAudioStreamBuilder_delete(builder);
            return false;
        }
        
        sampleRate_ = AAudioStream_getSampleRate(audioStream_);
        channelCount_ = AAudioStream_getChannelCount(audioStream_);
        framesPerBurst_ = AAudioStream_getFramesPerBurst(audioStream_);
        
        LOGD("Stream opened: %d Hz, %d channels, %d frames/burst",
             sampleRate_, channelCount_, framesPerBurst_);
        
        result = AAudioStream_requestStart(audioStream_);
        if (result != AAUDIO_OK) {
            LOGE("Failed to start stream: %s", AAudio_convertResultToText(result));
            AAudioStream_close(audioStream_);
            audioStream_ = nullptr;
            AAudioStreamBuilder_delete(builder);
            return false;
        }
        
        AAudioStreamBuilder_delete(builder);
        isRunning_ = true;
        LOGD("Audio engine started successfully");
        return true;
    }
    
    void stop() {
        std::lock_guard<std::mutex> lock(engineMutex_);
        if (audioStream_) {
            AAudioStream_requestStop(audioStream_);
            AAudioStream_close(audioStream_);
            audioStream_ = nullptr;
        }
        isRunning_ = false;
        LOGD("Audio engine stopped");
    }
    
    size_t loadSound(const float* samples, size_t sampleCount, float volume = 1.0f) {
        std::lock_guard<std::mutex> lock(soundsMutex_);
        
        SoundEffect sfx;
        sfx.samples.assign(samples, samples + sampleCount);
        sfx.volume = std::max(0.0f, std::min(1.0f, volume));
        sfx.playPosition = 0;
        sfx.playing = false;
        
        sounds_.push_back(sfx);
        return sounds_.size() - 1;
    }
    
    void playSound(size_t soundId, bool loop = false) {
        if (soundId >= sounds_.size()) return;
        
        std::lock_guard<std::mutex> lock(soundsMutex_);
        sounds_[soundId].playing = true;
        sounds_[soundId].loop = loop;
        sounds_[soundId].playPosition = 0;
    }
    
    void stopSound(size_t soundId) {
        if (soundId >= sounds_.size()) return;
        
        std::lock_guard<std::mutex> lock(soundsMutex_);
        sounds_[soundId].playing = false;
        sounds_[soundId].playPosition = 0;
    }
    
    void setVolume(size_t soundId, float volume) {
        if (soundId >= sounds_.size()) return;
        
        std::lock_guard<std::mutex> lock(soundsMutex_);
        sounds_[soundId].volume = std::max(0.0f, std::min(1.0f, volume));
    }
    
    bool isRunning() const { return isRunning_; }
    int32_t getSampleRate() const { return sampleRate_; }
    int32_t getChannelCount() const { return channelCount_; }
    
private:
    static aaudio_data_callback_result_t audioDataCallback(
        AAudioStream* stream,
        void* userData,
        void* audioData,
        int32_t numFrames) {
        
        auto* engine = static_cast<AudioEngine*>(userData);
        return engine->renderAudio(static_cast<float*>(audioData), numFrames);
    }
    
    static void audioErrorCallback(
        AAudioStream* stream,
        void* userData,
        aaudio_result_t error) {
        
        auto* engine = static_cast<AudioEngine*>(userData);
        engine->handleStreamError(error);
    }
    
    aaudio_data_callback_result_t renderAudio(float* audioData, int32_t numFrames) {
        memset(audioData, 0, numFrames * channelCount_ * sizeof(float));
        
        std::lock_guard<std::mutex> lock(soundsMutex_);
        
        size_t totalSamples = numFrames * channelCount_;
        bool anySoundPlaying = false;
        
        for (auto& sfx : sounds_) {
            if (!sfx.playing || sfx.samples.empty()) continue;
            
            anySoundPlaying = true;
            size_t pos = sfx.playPosition;
            
            for (int i = 0; i < totalSamples; i += channelCount_) {
                if (pos >= sfx.samples.size()) {
                    if (sfx.loop) {
                        pos = 0;
                    } else {
                        sfx.playing = false;
                        sfx.playPosition = 0;
                        break;
                    }
                }
                
                float sample = sfx.samples[pos] * sfx.volume;
                
                for (int ch = 0; ch < channelCount_; ++ch) {
                    audioData[i + ch] += sample;
                }
                
                pos++;
            }
            
            sfx.playPosition = pos;
        }
        
        if (anySoundPlaying) {
            for (int i = 0; i < totalSamples; ++i) {
                audioData[i] = std::max(-1.0f, std::min(1.0f, audioData[i]));
            }
        }
        
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    
    void handleStreamError(aaudio_result_t error) {
        LOGE("Stream error occurred: %s", AAudio_convertResultToText(error));
        
        if (error == AAUDIO_ERROR_DISCONNECTED) {
            LOGD("Attempting to restart stream...");
            stop();
            start(sampleRate_, framesPerBurst_);
        }
    }
    
    AAudioStream* audioStream_ = nullptr;
    std::atomic<bool> isRunning_{false};
    int32_t sampleRate_ = 48000;
    int32_t channelCount_ = 2;
    int32_t framesPerBurst_ = 192;
    
    std::vector<SoundEffect> sounds_;
    std::mutex soundsMutex_;
    std::mutex engineMutex_;
};

// Helper function to create simple tone
std::vector<float> generateSineWave(float frequency, float duration, 
                                    int32_t sampleRate, float amplitude = 0.5f) {
    size_t sampleCount = static_cast<size_t>(duration * sampleRate);
    std::vector<float> samples(sampleCount);
    
    float angularFreq = 2.0f * M_PI * frequency / sampleRate;
    
    for (size_t i = 0; i < sampleCount; ++i) {
        samples[i] = amplitude * sinf(angularFreq * i);
    }
    
    return samples;
}

// Example usage:
extern "C" JNIEXPORT jlong JNICALL
Java_com_example_audio_AudioEngine_createEngine(JNIEnv* env, jobject thiz) {
    auto* engine = new AudioEngine();
    return reinterpret_cast<jlong>(engine);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_example_audio_AudioEngine_startEngine(JNIEnv* env, jobject thiz, 
                                               jlong enginePtr, 
                                               jint sampleRate,
                                               jint framesPerBurst) {
    auto* engine = reinterpret_cast<AudioEngine*>(enginePtr);
    if (!engine) return JNI_FALSE;
    
    return engine->start(sampleRate, framesPerBurst) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_example_audio_AudioEngine_loadSound(JNIEnv* env, jobject thiz,
                                             jlong enginePtr,
                                             jfloatArray samples,
                                             jfloat volume) {
    auto* engine = reinterpret_cast<AudioEngine*>(enginePtr);
    if (!engine) return -1;
    
    jsize length = env->GetArrayLength(samples);
    jfloat* elements = env->GetFloatArrayElements(samples, nullptr);
    
    size_t soundId = engine->loadSound(elements, length, volume);
    
    env->ReleaseFloatArrayElements(samples, elements, 0);
    return static_cast<jlong>(soundId);
}

extern "C" JNIEXPORT void JNICALL
Java_com_example_audio_AudioEngine_playSound(JNIEnv* env, jobject thiz,
                                             jlong enginePtr,
                                             jlong soundId,
                                             jboolean loop) {
    auto* engine = reinterpret_cast<AudioEngine*>(enginePtr);
    if (!engine) return;
    
    engine->playSound(soundId, loop);
}

extern "C" JNIEXPORT void JNICALL
Java_com_example_audio_AudioEngine_stopEngine(JNIEnv* env, jobject thiz,
                                              jlong enginePtr) {
    auto* engine = reinterpret_cast<AudioEngine*>(enginePtr);
    if (!engine) return;
    
    engine->stop();
}

extern "C" JNIEXPORT void JNICALL
Java_com_example_audio_AudioEngine_destroyEngine(JNIEnv* env, jobject thiz,
                                                 jlong enginePtr) {
    auto* engine = reinterpret_cast<AudioEngine*>(enginePtr);
    delete engine;
}
