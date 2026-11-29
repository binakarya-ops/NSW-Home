#pragma once
// The menu sounds' mixer of the SDL2 build (src/port/main_sdl.cpp), free of
// SDL so tools/sdl_sound_test can run it without an audio device.
//
// Issue #13 on Linux: up to 0.3.5 the SDL build played one sound at a time
// with SDL_ClearQueuedAudio + SDL_QueueAudio. Every new sound cut the one
// still playing in the middle of a wave: a step of up to the sound's full
// amplitude between two samples (12 800 of 32 767 for the "no more" thud),
// heard as a click. Scrolling fast, or holding a direction against the end of
// a list (the thud every 30-60 ms), turned that into crackling.
//
// Now it follows the Windows mixer (main.cpp: DecodeClip, MixInto, PlaySfx's
// rules), mixed in the device's callback:
//   * sounds overlap, as on Windows; nothing is ever cut without a fade;
//   * a sound asked for by the same press a moment ago (kSameInstantMs) takes
//     the earlier one's place, faded out over 2 ms;
//   * a long sound started again gives way to itself over 10 ms;
//   * at most kMaxVoices sound at once, the oldest fades out (2 ms);
//   * a sum too loud for 16 bits lowers the level just enough and lets it
//     come back over 0.2 s (no clipping, no wrap-around);
//   * sounds are converted once to the device's rate by interpolation.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sfxmix {

constexpr size_t kMaxVoices = 16;
constexpr double kSameInstantMs = 12;

struct Clip {
    std::vector<int16_t> pcm; // stereo, at the device's rate
};

// RIFF/WAVE, PCM 16-bit, one or two channels -> stereo at `outRate`.
inline bool DecodeClip(const std::vector<uint8_t>& w, int outRate, Clip& clip) {
    clip.pcm.clear();
    if (outRate < 8000 || w.size() < 44 || memcmp(w.data(), "RIFF", 4) || memcmp(w.data() + 8, "WAVE", 4)) return false;
    uint16_t channels = 0, bits = 0, format = 0;
    uint32_t rate = 0;
    const uint8_t* data = nullptr;
    size_t dataLen = 0;
    for (size_t at = 12; at + 8 <= w.size();) {
        uint32_t len;
        memcpy(&len, &w[at + 4], 4);
        const size_t body = at + 8;
        if (len > w.size() - body) len = static_cast<uint32_t>(w.size() - body);
        if (!memcmp(&w[at], "fmt ", 4) && len >= 16) {
            memcpy(&format, &w[body], 2);
            memcpy(&channels, &w[body + 2], 2);
            memcpy(&rate, &w[body + 4], 4);
            memcpy(&bits, &w[body + 14], 2);
        } else if (!memcmp(&w[at], "data", 4)) {
            data = w.data() + body;
            dataLen = len;
        }
        at = body + len + (len & 1);
    }
    if (!data || format != 1 || bits != 16 || channels < 1 || channels > 2 || rate < 8000) return false;
    const size_t frames = dataLen / (2u * channels);
    if (!frames) return false;
    auto sample = [&](size_t frame, int ch) {
        int16_t v;
        memcpy(&v, data + (frame * channels + (channels == 2 ? ch : 0)) * 2, 2);
        return v;
    };
    const uint64_t out = static_cast<uint64_t>(outRate);
    const size_t outFrames = static_cast<size_t>(static_cast<uint64_t>(frames) * out / rate);
    clip.pcm.resize(outFrames * 2);
    for (size_t i = 0; i < outFrames; i++) {
        const uint64_t num = static_cast<uint64_t>(i) * rate;
        const size_t a = (std::min)(frames - 1, static_cast<size_t>(num / out)), b = (std::min)(frames - 1, a + 1);
        const float f = static_cast<float>(num % out) / static_cast<float>(out);
        for (int ch = 0; ch < 2; ch++) {
            const float va = sample(a, ch), vb = sample(b, ch);
            clip.pcm[i * 2 + ch] = static_cast<int16_t>(lroundf(va + (vb - va) * f));
        }
    }
    return outFrames > 0;
}

struct Voice {
    const Clip* clip;
    size_t pos;     // frames played
    float gain;
    float step;     // above 0: fading out by this much a frame, dropped at 0
    int id;
    unsigned press; // the press it was asked for by
    double born;    // ... and when, in milliseconds
};

// Not thread-safe: the caller holds the device's lock around Play and Mix.
struct Mixer {
    int rate = 48000;
    std::vector<Voice> voices;
    std::vector<float> sum;
    float level = 1.0f; // below 1 while a sum too loud for 16 bits is being held down

    // Sizes the buffers up front so Mix never allocates on the audio thread
    // for callbacks up to maxFrames (bigger ones still work, allocating once).
    void Reserve(int maxFrames) {
        sum.reserve(static_cast<size_t>(maxFrames) * 2);
        voices.reserve(32);
    }

    float Fade(double seconds) const { return 1.0f / static_cast<float>(seconds * rate); }

    void Play(const Clip* clip, int id, unsigned press, double nowMs) {
        if (!clip || clip->pcm.empty()) return;
        for (size_t v = 0; v < voices.size();) {
            Voice& o = voices[v];
            if (o.step <= 0 && o.press == press && nowMs - o.born < kSameInstantMs) {
                // Asked for by the same press a moment ago: this one takes its place.
                if (o.pos == 0) {
                    voices.erase(voices.begin() + static_cast<ptrdiff_t>(v));
                    continue;
                }
                o.step = Fade(0.002);
            } else if (o.step <= 0 && o.id == id && o.clip->pcm.size() / 2 > static_cast<size_t>(rate / 4)) {
                // A long sound started again gives way to itself; clicks simply overlap.
                o.step = Fade(0.010);
            }
            v++;
        }
        size_t sounding = 0;
        for (const Voice& o : voices) sounding += o.step <= 0;
        for (size_t v = 0; v < voices.size() && sounding >= kMaxVoices; v++) {
            if (voices[v].step > 0) continue;
            sounding--;
            if (voices[v].pos == 0) voices.erase(voices.begin() + static_cast<ptrdiff_t>(v--));
            else voices[v].step = Fade(0.002);
        }
        voices.push_back({clip, 0, 1.0f, 0.0f, id, press, nowMs});
    }

    // Mixes `frames` stereo int16 frames into dst and drops the voices that have ended.
    void Mix(int16_t* dst, int frames) {
        sum.assign(static_cast<size_t>(frames) * 2, 0.0f);
        for (size_t v = 0; v < voices.size();) {
            Voice& vc = voices[v];
            const std::vector<int16_t>& pcm = vc.clip->pcm;
            const size_t len = pcm.size() / 2;
            bool done = false;
            for (int i = 0; i < frames && !done && vc.pos < len; i++) {
                sum[static_cast<size_t>(i) * 2] += static_cast<float>(pcm[vc.pos * 2]) * vc.gain;
                sum[static_cast<size_t>(i) * 2 + 1] += static_cast<float>(pcm[vc.pos * 2 + 1]) * vc.gain;
                vc.pos++;
                if (vc.step > 0) {
                    vc.gain -= vc.step;
                    done = vc.gain <= 0;
                }
            }
            if (done || vc.pos >= len) voices.erase(voices.begin() + static_cast<ptrdiff_t>(v));
            else v++;
        }
        const float full = 32767.0f, back = 1.0f / (0.2f * static_cast<float>(rate));
        for (size_t i = 0; i + 1 < sum.size(); i += 2) {
            const float l = sum[i], r = sum[i + 1];
            const float peak = (std::max)(l < 0 ? -l : l, r < 0 ? -r : r);
            if (peak * level > full) level = full / peak;
            dst[i] = static_cast<int16_t>((std::max)(-32767L, (std::min)(32767L, lroundf(l * level))));
            dst[i + 1] = static_cast<int16_t>((std::max)(-32767L, (std::min)(32767L, lroundf(r * level))));
            level = (std::min)(1.0f, level + back);
        }
    }
};

} // namespace sfxmix
