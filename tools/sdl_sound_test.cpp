// tools/sdl_sound_test: issue #13 on Linux (the SDL2 build's menu sounds
// crackle when scrolling, worst when holding a direction against the end of a
// list). Runs the SDL build's real mixer (src/sfxmix.h, the code the device's
// callback calls) offline on the built-in sounds: no audio device, nothing is
// played. `--old` runs the 0.3.5 SDL path instead: one voice, a new sound
// replaces the old one (SDL_ClearQueuedAudio + SDL_QueueAudio) at the next
// device buffer, without a fade.
//
//   sdl_sound_test [--old] [wav-dir]      exit 1 when a check fails
//
// Scenarios: the end-of-list thud held at 30/40/50/60 ms repeats, fast
// scrolling (a move every 30-60 ms, now and then the move and the thud of
// the same press), alternating clicks; at device rates 44.1 and 48 kHz and
// callback buffers of 64-4096 frames.
// Checks: no click (Measure: a kink above kClickKink, a sound cut in the
// middle of its wave or wrapped past full scale), and the same output
// whatever way the callback's buffer is split.
#include "../src/sfxmix.h"
#include <cstdio>
#include <random>
#include <string>
#include <vector>
using namespace std;

constexpr int kClickKink = 1000;

// The SDL build's Synth and built-in sounds (src/port/main_sdl.cpp, InitSounds).
struct Note { float freq, start, len, vol; };
vector<uint8_t> Synth(const vector<Note>& notes) {
    const int rate = 44100; float total = 0;
    for (auto& n : notes) total = max(total, n.start + n.len);
    int count = (int)(total * rate); vector<float> mixBuf(count, 0.0f);
    for (auto& n : notes) {
        int s0 = (int)(n.start * rate), len = (int)(n.len * rate);
        for (int i = 0; i < len && s0 + i < count; i++) {
            float t = (float)i / rate;
            float env = min(1.0f, t / 0.004f) * expf(-t * 5.0f / n.len);
            mixBuf[s0 + i] += sinf(6.2831853f * n.freq * t) * env * n.vol;
        }
    }
    vector<uint8_t> wav(44 + count * 2);
    auto put32 = [&](int o, uint32_t v) { memcpy(&wav[o], &v, 4); };
    auto put16 = [&](int o, uint16_t v) { memcpy(&wav[o], &v, 2); };
    memcpy(&wav[0], "RIFF", 4); put32(4, 36 + count * 2); memcpy(&wav[8], "WAVEfmt ", 8);
    put32(16, 16); put16(20, 1); put16(22, 1); put32(24, rate); put32(28, rate * 2); put16(32, 2); put16(34, 16);
    memcpy(&wav[36], "data", 4); put32(40, count * 2);
    for (int i = 0; i < count; i++) { float v = max(-1.0f, min(1.0f, mixBuf[i])); put16(44 + i * 2, (uint16_t)(int16_t)(v * 32000)); }
    return wav;
}
enum { Move, Ok, Back, Bump, Count };
const char* kName[] = {"Move", "Ok", "Back", "Bump"};
vector<uint8_t> wavs[Count];

struct Event { double ms; int id; unsigned press; };

// Renders `events` through the device's callback, `chunk` frames at a time.
vector<int16_t> Render(const vector<Event>& events, int rate, int chunk, bool old, double totalMs) {
    sfxmix::Clip clips[Count];
    for (int i = 0; i < Count; i++) sfxmix::DecodeClip(wavs[i], rate, clips[i]);
    const size_t frames = (size_t)(totalMs * rate / 1000);
    vector<int16_t> out(frames * 2, 0);
    sfxmix::Mixer mix;
    mix.rate = rate;
    const sfxmix::Clip* cur = nullptr; size_t curPos = 0; // --old: the one voice
    size_t next = 0;
    for (size_t at = 0; at < frames; at += chunk) {
        const int n = (int)min<size_t>(chunk, frames - at);
        const double now = at * 1000.0 / rate;
        // What PlaySfx was asked for while the previous buffer played.
        for (; next < events.size() && events[next].ms <= now; next++) {
            const Event& e = events[next];
            if (old) { cur = &clips[e.id]; curPos = 0; }
            else mix.Play(&clips[e.id], e.id, e.press, e.ms);
        }
        int16_t* dst = &out[at * 2];
        if (old) {
            for (int i = 0; i < n; i++) {
                if (cur && curPos < cur->pcm.size() / 2) { dst[i * 2] = cur->pcm[curPos * 2]; dst[i * 2 + 1] = cur->pcm[curPos * 2 + 1]; curPos++; }
                else dst[i * 2] = dst[i * 2 + 1] = 0;
            }
        } else {
            mix.Mix(dst, n);
        }
    }
    return out;
}

// A click is a kink: the wave leaving the line its last two samples drew
// (second difference). A sound's own wave bends gently (the sharpest of the
// built-in ones, 1 400 Hz, by a few hundred); a sound cut in the middle of
// its wave, or a wrap-around past full scale, bends by thousands.
struct Stats { int maxKink = 0, clicks = 0, full = 0; };
Stats Measure(const vector<int16_t>& pcm) {
    Stats s;
    for (size_t i = 0; i < pcm.size(); i++) {
        s.full += pcm[i] >= 32767 || pcm[i] <= -32767;
        if (i >= 4) {
            const int k = abs((int)pcm[i] - 2 * (int)pcm[i - 2] + (int)pcm[i - 4]);
            s.maxKink = max(s.maxKink, k);
            s.clicks += k > kClickKink;
        }
    }
    return s;
}

void WriteWav(const string& path, const vector<int16_t>& pcm, int rate) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    uint32_t data = (uint32_t)(pcm.size() * 2), v32; uint16_t v16;
    fwrite("RIFF", 1, 4, f); v32 = 36 + data; fwrite(&v32, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v32 = 16; fwrite(&v32, 4, 1, f); v16 = 1; fwrite(&v16, 2, 1, f); v16 = 2; fwrite(&v16, 2, 1, f);
    v32 = rate; fwrite(&v32, 4, 1, f); v32 = rate * 4; fwrite(&v32, 4, 1, f); v16 = 4; fwrite(&v16, 2, 1, f); v16 = 16; fwrite(&v16, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(pcm.data(), 2, pcm.size(), f); fclose(f);
}

int main(int argc, char** argv) {
    bool old = false; string dir;
    for (int i = 1; i < argc; i++) { string a = argv[i]; if (a == "--old") old = true; else dir = a; }
    wavs[Move] = Synth({{1400, 0, 0.045f, 0.22f}});
    wavs[Ok] = Synth({{880, 0, 0.07f, 0.25f}, {1320, 0.05f, 0.12f, 0.25f}});
    wavs[Back] = Synth({{700, 0, 0.06f, 0.22f}, {470, 0.045f, 0.11f, 0.22f}});
    wavs[Bump] = Synth({{170, 0, 0.11f, 0.4f}});
    int natural = 0;
    for (int i = 0; i < Count; i++) {
        sfxmix::Clip c; sfxmix::DecodeClip(wavs[i], 48000, c);
        natural = max(natural, Measure(c.pcm).maxKink);
    }
    printf("%s SDL mixer; the sounds' own sharpest bend: %d, click above %d\n", old ? "0.3.5 (one voice, cut)" : "new", natural, kClickKink);

    struct Scenario { string name; vector<Event> ev; double ms; };
    vector<Scenario> sc;
    for (int rep : {30, 40, 50, 60}) {
        Scenario s{"held thud every " + to_string(rep) + " ms", {}, 2200};
        unsigned p = 0;
        for (double t = 0; t < 2000; t += rep) s.ev.push_back({t, Bump, ++p});
        sc.push_back(s);
    }
    {
        Scenario s{"fast scroll 30-60 ms, thud at the ends", {}, 4200};
        mt19937 rng(13); uniform_int_distribution<int> gap(30, 60);
        unsigned p = 0; int pos = 0, dir1 = 1;
        for (double t = 0; t < 4000; t += gap(rng)) {
            ++p; s.ev.push_back({t, Move, p});
            pos += dir1;
            if (pos == 0 || pos == 12) { s.ev.push_back({t + 1, Bump, p}); dir1 = -dir1; } // the click and the thud of one press
        }
        sc.push_back(s);
    }
    {
        Scenario s{"clicks Ok/Back every 80 ms", {}, 2200};
        unsigned p = 0;
        for (double t = 0; t < 2000; t += 80) { ++p; s.ev.push_back({t, (int)(p & 1 ? Ok : Back), p}); }
        sc.push_back(s);
    }

    bool fail = false;
    for (auto& s : sc) {
        for (int rate : {48000, 44100}) {
            Stats worst;
            for (int chunk : {64, 256, 1024, 4096}) {
                auto pcm = Render(s.ev, rate, chunk, old, s.ms);
                Stats st = Measure(pcm);
                worst.maxKink = max(worst.maxKink, st.maxKink); worst.clicks = max(worst.clicks, st.clicks); worst.full = max(worst.full, st.full);
                if (chunk == 1024 && !dir.empty()) {
                    string f = dir + "/sdl_" + (old ? "old_" : "new_") + to_string(rate) + "_" + to_string(&s - &sc[0]) + ".wav";
                    WriteWav(f, pcm, rate);
                }
            }
            const bool ok = worst.clicks == 0;
            printf("  %-40s %5d Hz: sharpest bend %5d, clicks %4d, at full scale %3d  %s\n", s.name.c_str(), rate,
                   worst.maxKink, worst.clicks, worst.full, ok ? "ok" : "FAIL");
            fail |= !ok;
        }
    }
    // Splitting the callback's buffer must not change the mix (state carried across calls).
    if (!old) {
        sfxmix::Clip clip; sfxmix::DecodeClip(wavs[Bump], 48000, clip);
        auto run = [&](int chunk) {
            sfxmix::Mixer m; m.rate = 48000; vector<int16_t> out(48000 * 2);
            for (int k = 0; k < 20; k++) m.Play(&clip, Bump, (unsigned)k + 1, 0); // 20 at once: limiter and voice cap
            for (int at = 0; at < 48000; at += chunk) m.Mix(&out[at * 2], min(chunk, 48000 - at));
            return out;
        };
        auto a = run(48000), b = run(97);
        Stats st = Measure(a);
        const bool ok = a == b && st.maxKink < 2000; // 16 thuds in phase: the limiter holds them, no wrap (that bends by ~65 000)
        printf("  20 thuds at once, one buffer vs 97-frame buffers: %s, sharpest bend %d  %s\n", a == b ? "identical" : "DIFFERENT", st.maxKink, ok ? "ok" : "FAIL");
        fail |= !ok;
    }
    printf(fail ? "FAILED\n" : "all ok\n");
    return fail ? 1 : 0;
}
