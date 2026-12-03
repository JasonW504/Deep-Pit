#pragma once
// ---------------------------------------------------------------------------
//  audio.h  -  fully procedural soundtrack for a prison mine.
//
//  Everything is synthesised in real time, so there are no audio assets:
//    * a dark drone pad (A minor) with slow swells, air and rumble
//    * water drips and cave reverb
//    * distant miners swinging pickaxes (metallic "tinks" in irregular bursts)
//    * rattling shackles / chains
//    * moaning and coughing prisoners (formant-filtered voice)
//    * a sparse plucked lute (Karplus-Strong) for the medieval feel
//    * rare rockfall thuds, plus a heartbeat that rises when enemies hunt you
//  Plus short gameplay sound effects (swing, hit, hurt, pickup, ...).
// ---------------------------------------------------------------------------
#include <SDL.h>
#include <cmath>
#include <cstdint>
#include <vector>

enum class Sfx { Swing, Hit, Hurt, Pickup, Step, Dodge, Torch, Gate, Door, Death, Block, Land };

class Audio {
public:
    ~Audio() { shutdown(); }

    bool init() {
        SDL_AudioSpec want{}, have{};
        want.freq = 44100;
        want.format = AUDIO_F32SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = &Audio::callback;
        want.userdata = this;
        dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (!dev_) return false;
        sr_ = (float)have.freq;
        initReverb();
        seedEvents();
        SDL_PauseAudioDevice(dev_, 0);
        return true;
    }

    void shutdown() {
        if (dev_) { SDL_CloseAudioDevice(dev_); dev_ = 0; }
    }

    void setMuted(bool m) { muted_ = m; }
    bool muted() const { return muted_; }

    // 0..1  how aggressively the player is being hunted
    void setTension(float t) { tensionTarget_ = t < 0 ? 0 : (t > 1 ? 1 : t); }

    // 0 = first level ... slightly changes the pad colour per level
    void setDepth(int d) { depth_ = d; }

    void play(Sfx s, float pan = 0.f, float vol = 1.f) {
        if (!dev_) return;
        SDL_LockAudioDevice(dev_);
        spawnSfx(s, pan, vol);
        SDL_UnlockAudioDevice(dev_);
    }

private:
    // ----- small helpers ---------------------------------------------------
    uint32_t rng_ = 0x1234567u;
    float rnd() {                       // 0..1
        rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
        return (rng_ & 0xFFFFFF) / 16777216.0f;
    }
    float rr(float a, float b) { return a + (b - a) * rnd(); }
    float noise() { return rnd() * 2.f - 1.f; }

    struct Svf {                         // state-variable band-pass
        float ic1 = 0, ic2 = 0;
        float bp(float in, float fc, float q, float sr) {
            float g = std::tan(3.14159265f * fc / sr);
            float k = 1.f / q;
            float a1 = 1.f / (1.f + g * (g + k));
            float a2 = g * a1;
            float a3 = g * a2;
            float v3 = in - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.f * v1 - ic1;
            ic2 = 2.f * v2 - ic2;
            return v1 * k;
        }
    };

    enum VType { V_NONE, V_DRIP, V_TINK, V_CHAIN, V_MOAN, V_COUGH, V_LUTE, V_THUD,
                 V_SWING, V_HIT, V_HURT, V_PICK, V_STEP, V_CRACKLE, V_SCRAPE };

    struct Voice {
        VType type = V_NONE;
        float age = 0, dur = 1, amp = 1, pan = 0, f = 440;
        double ph = 0, ph4[4] = {0, 0, 0, 0};
        float tm[6] = {0, 0, 0, 0, 0, 0};
        Svf s1, s2;
        float lp = 0;
        float ks[1024];
        int ksLen = 0, ksPos = 0;
    };
    static constexpr int kVoices = 40;
    Voice voices_[kVoices];
    int nextVoice_ = 0;

    Voice* alloc(VType t, float dur, float amp, float pan, float f) {
        for (int i = 0; i < kVoices; ++i) {
            int idx = (nextVoice_ + i) % kVoices;
            if (voices_[idx].type == V_NONE) { nextVoice_ = idx + 1; return init(voices_[idx], t, dur, amp, pan, f); }
        }
        Voice& v = voices_[nextVoice_++ % kVoices];       // steal oldest
        return init(v, t, dur, amp, pan, f);
    }
    Voice* init(Voice& v, VType t, float dur, float amp, float pan, float f) {
        v.type = t; v.age = 0; v.dur = dur; v.amp = amp; v.pan = pan; v.f = f;
        v.ph = 0; for (double& p : v.ph4) p = 0;
        for (float& x : v.tm) x = 0;
        v.s1 = Svf(); v.s2 = Svf(); v.lp = 0; v.ksLen = 0; v.ksPos = 0;
        return &v;
    }

    // ----- reverb (cave) ---------------------------------------------------
    struct Comb {
        std::vector<float> b; size_t i = 0; float lp = 0;
        void init(size_t n) { b.assign(n, 0.f); i = 0; lp = 0; }
        float run(float in, float fb, float damp) {
            float o = b[i];
            lp = o * (1.f - damp) + lp * damp;
            b[i] = in + lp * fb;
            if (++i >= b.size()) i = 0;
            return o;
        }
    };
    struct Allpass {
        std::vector<float> b; size_t i = 0;
        void init(size_t n) { b.assign(n, 0.f); i = 0; }
        float run(float in) {
            float d = b[i];
            float o = -in + d;
            b[i] = in + d * 0.5f;
            if (++i >= b.size()) i = 0;
            return o;
        }
    };
    Comb combL_[4], combR_[4];
    Allpass apL_[2], apR_[2];
    void initReverb() {
        const size_t cl[4] = {3313, 3547, 3251, 3089};
        const size_t cr[4] = {3371, 3607, 3299, 3137};
        for (int i = 0; i < 4; ++i) { combL_[i].init(cl[i]); combR_[i].init(cr[i]); }
        apL_[0].init(1117); apL_[1].init(557);
        apR_[0].init(1171); apR_[1].init(601);
    }

    // ----- scheduled ambient events ---------------------------------------
    struct Miner { double next; int left; float f; float pan; };
    Miner miners_[3];
    double nextDrip_ = 0, nextChain_ = 0, nextMoan_ = 0, nextCough_ = 0,
           nextThud_ = 0, nextLute_ = 0, nextBeat_ = 0, nextCrackle_ = 0;
    int luteLeft_ = 0, luteIdx_ = 2;

    void seedEvents() {
        nextDrip_ = 0.5 * sr_;   nextChain_ = 3.0 * sr_; nextMoan_ = 5.0 * sr_;
        nextCough_ = 9.0 * sr_;  nextThud_ = 14.0 * sr_; nextLute_ = 4.0 * sr_;
        nextBeat_ = 0;           nextCrackle_ = 0;
        for (int i = 0; i < 3; ++i) {
            miners_[i].next = (1.0 + i * 1.7) * sr_;
            miners_[i].left = 3;
            miners_[i].f = 780.f + 260.f * i;
            miners_[i].pan = -0.8f + 0.8f * i;
        }
    }

    void schedule() {
        double now = (double)clock_;
        if (now >= nextDrip_) {
            alloc(V_DRIP, 0.35f, rr(0.06f, 0.14f), rr(-0.9f, 0.9f), rr(900.f, 2300.f));
            nextDrip_ = now + rr(0.5f, 2.6f) * sr_;
        }
        for (Miner& m : miners_) {
            if (now >= m.next) {
                alloc(V_TINK, 0.7f, rr(0.07f, 0.12f), m.pan, m.f * rr(0.97f, 1.04f));
                alloc(V_THUD, 0.35f, 0.05f, m.pan, 75.f);
                if (--m.left > 0) m.next = now + rr(0.55f, 0.85f) * sr_;
                else { m.left = (int)rr(2.f, 6.f); m.next = now + rr(3.f, 9.f) * sr_; }
            }
        }
        if (now >= nextChain_) {
            Voice* v = alloc(V_CHAIN, 0.7f, rr(0.05f, 0.1f), rr(-0.8f, 0.8f), rr(2200.f, 3600.f));
            float t = 0;
            for (float& x : v->tm) { x = t; t += rr(0.04f, 0.11f); }
            nextChain_ = now + rr(2.5f, 7.f) * sr_;
        }
        if (now >= nextMoan_) {
            alloc(V_MOAN, rr(1.8f, 3.4f), rr(0.10f, 0.17f), rr(-0.9f, 0.9f), rr(95.f, 165.f));
            nextMoan_ = now + rr(6.f, 15.f) * sr_;
        }
        if (now >= nextCough_) {
            alloc(V_COUGH, 0.6f, rr(0.08f, 0.14f), rr(-0.9f, 0.9f), 0);
            nextCough_ = now + rr(9.f, 22.f) * sr_;
        }
        if (now >= nextThud_) {
            alloc(V_THUD, 2.2f, 0.28f, rr(-0.5f, 0.5f), 48.f);
            nextThud_ = now + rr(16.f, 38.f) * sr_;
        }
        if (now >= nextCrackle_) {
            alloc(V_CRACKLE, 0.5f, 0.05f, rr(-0.9f, 0.9f), 0);
            nextCrackle_ = now + rr(0.8f, 3.2f) * sr_;
        }
        if (now >= nextLute_) {
            // sparse A-minor-pentatonic phrases
            static const float scale[7] = {110.f, 130.81f, 146.83f, 164.81f, 196.f, 220.f, 261.63f};
            if (luteLeft_ <= 0) luteLeft_ = (int)rr(2.f, 5.f);
            luteIdx_ += (int)rr(-2.f, 3.f);
            if (luteIdx_ < 0) luteIdx_ = 1;
            if (luteIdx_ > 6) luteIdx_ = 5;
            Voice* v = alloc(V_LUTE, 4.5f, 0.17f, rr(-0.25f, 0.25f), scale[luteIdx_]);
            v->ksLen = (int)(sr_ / v->f);
            if (v->ksLen > 1023) v->ksLen = 1023;
            float prev = 0;
            for (int i = 0; i < v->ksLen; ++i) { prev = 0.6f * prev + 0.4f * noise(); v->ks[i] = prev * 2.f; }
            --luteLeft_;
            if (luteLeft_ > 0) nextLute_ = now + rr(0.45f, 1.1f) * sr_;
            else nextLute_ = now + rr(5.f, 12.f) * sr_;
        }
        if (tension_ > 0.12f && now >= nextBeat_) {
            alloc(V_THUD, 0.5f, 0.32f * tension_, 0.f, 52.f);
            nextBeat_ = now + (0.95f - 0.45f * tension_) * sr_;
        }
    }

    void spawnSfx(Sfx s, float pan, float vol) {
        switch (s) {
        case Sfx::Swing:  alloc(V_SWING, 0.18f, 0.22f * vol, pan, 1.f); break;
        case Sfx::Dodge:  alloc(V_SWING, 0.28f, 0.16f * vol, pan, 0.55f); break;
        case Sfx::Hit:    alloc(V_HIT, 0.25f, 0.55f * vol, pan, 150.f); break;
        case Sfx::Block:  alloc(V_TINK, 0.5f, 0.35f * vol, pan, 1500.f); alloc(V_HIT, 0.15f, 0.2f * vol, pan, 220.f); break;
        case Sfx::Hurt:   alloc(V_HURT, 0.3f, 0.4f * vol, pan, 330.f); alloc(V_HIT, 0.2f, 0.4f * vol, pan, 110.f); break;
        case Sfx::Pickup: alloc(V_PICK, 0.35f, 0.25f * vol, pan, 660.f); break;
        case Sfx::Step:   alloc(V_STEP, 0.10f, 0.14f * vol, pan, rr(70.f, 110.f)); break;
        case Sfx::Land:   alloc(V_STEP, 0.16f, 0.24f * vol, pan, 60.f); break;
        case Sfx::Torch:  alloc(V_CRACKLE, 0.5f, 0.22f * vol, pan, 0); break;
        case Sfx::Gate: {
            alloc(V_SCRAPE, 1.1f, 0.25f * vol, pan, 90.f);
            Voice* v = alloc(V_CHAIN, 0.7f, 0.25f * vol, pan, 2600.f);
            float t = 0; for (float& x : v->tm) { x = t; t += 0.07f; }
            alloc(V_THUD, 0.8f, 0.4f * vol, pan, 55.f);
            break; }
        case Sfx::Door:   alloc(V_SCRAPE, 0.5f, 0.18f * vol, pan, 140.f); alloc(V_PICK, 0.5f, 0.12f * vol, pan, 330.f); break;
        case Sfx::Death:  alloc(V_MOAN, 1.4f, 0.3f * vol, pan, 85.f); alloc(V_THUD, 0.8f, 0.4f * vol, pan, 50.f); break;
        }
    }

    // ----- per-voice synthesis --------------------------------------------
    float voiceSample(Voice& v) {
        const float dt = 1.f / sr_;
        const float t = v.age;
        v.age += dt;
        if (v.age > v.dur) { v.type = V_NONE; return 0.f; }
        const float TWO_PI = 6.2831853f;
        float s = 0.f;
        switch (v.type) {
        case V_DRIP: {
            float f = v.f * (1.f + 1.6f * (1.f - std::exp(-t * 55.f)));
            v.ph += f * dt;
            s = std::sin(TWO_PI * (float)v.ph) * std::exp(-t * 28.f);
            break; }
        case V_TINK: {
            static const float pr[4] = {1.f, 2.76f, 5.40f, 8.93f};
            static const float pa[4] = {1.f, 0.55f, 0.30f, 0.15f};
            static const float pd[4] = {10.f, 16.f, 28.f, 46.f};
            for (int k = 0; k < 4; ++k) {
                v.ph4[k] += v.f * pr[k] * dt;
                s += std::sin(TWO_PI * (float)v.ph4[k]) * pa[k] * std::exp(-t * pd[k]);
            }
            s = s * 0.45f + noise() * std::exp(-t * 400.f) * 0.5f;
            break; }
        case V_CHAIN: {
            float env = 0.f;
            for (int k = 0; k < 6; ++k) {
                float d = t - v.tm[k];
                if (d > 0.f) env += std::exp(-d * 38.f) * (k % 2 ? 0.7f : 1.f);
            }
            v.ph4[0] += v.f * dt;       v.ph4[1] += v.f * 1.52f * dt;
            float metal = std::sin(TWO_PI * (float)v.ph4[0]) + 0.6f * std::sin(TWO_PI * (float)v.ph4[1]);
            float hp = noise() - v.lp; v.lp += 0.35f * (noise() - v.lp);
            s = (metal * 0.5f + hp * 0.5f) * env * 0.5f;
            break; }
        case V_MOAN: {
            float prog = t / v.dur;
            float vib = 1.f + 0.02f * std::sin(TWO_PI * 5.1f * t);
            float f = v.f * (1.f - 0.18f * prog) * vib;
            v.ph += f * dt;
            float saw = 2.f * ((float)v.ph - std::floor((float)v.ph)) - 1.f;
            float src = saw * 0.8f + noise() * 0.15f;
            float env = std::sin(3.14159265f * prog);
            env *= env;
            float a = v.s1.bp(src, 520.f + 120.f * std::sin(prog * 3.f), 5.f, sr_);
            float b = v.s2.bp(src, 1050.f - 250.f * prog, 6.f, sr_) * 0.55f;
            s = (a + b) * env * 1.6f;
            break; }
        case V_COUGH: {
            float env = std::exp(-t * 26.f) + 0.8f * ((t > 0.19f) ? std::exp(-(t - 0.19f) * 22.f) : 0.f);
            float n = noise();
            float body = v.s1.bp(n, 850.f, 1.4f, sr_);
            v.ph += 135.0 * dt;
            float buzz = (2.f * ((float)v.ph - std::floor((float)v.ph)) - 1.f) * 0.3f;
            s = (body + v.s2.bp(buzz, 600.f, 3.f, sr_)) * env;
            break; }
        case V_LUTE: {
            if (v.ksLen < 2) { s = 0; break; }
            int n = (v.ksPos + 1) % v.ksLen;
            s = v.ks[v.ksPos];
            v.ks[v.ksPos] = 0.5f * (v.ks[v.ksPos] + v.ks[n]) * 0.9965f;
            v.ksPos = n;
            float fade = (v.dur - t) < 0.5f ? (v.dur - t) / 0.5f : 1.f;
            s *= fade;
            break; }
        case V_THUD: {
            float f = v.f * (1.f + 0.6f * std::exp(-t * 18.f));
            v.ph += f * dt;
            v.lp += 0.02f * (noise() - v.lp);
            float decay = v.dur > 1.5f ? 2.2f : 9.f;
            s = (std::sin(TWO_PI * (float)v.ph) + v.lp * 3.f) * std::exp(-t * decay);
            break; }
        case V_SWING: {
            float prog = t / v.dur;
            float fc = (500.f + 2400.f * prog) * v.f;
            float env = std::sin(3.14159265f * prog);
            s = v.s1.bp(noise(), fc, 1.6f, sr_) * env * 1.4f;
            break; }
        case V_HIT: {
            float f = v.f * std::exp(-t * 12.f);
            v.ph += f * dt;
            s = std::sin(TWO_PI * (float)v.ph) * std::exp(-t * 20.f)
              + noise() * std::exp(-t * 55.f) * 0.7f;
            break; }
        case V_HURT: {
            float f = v.f * std::exp(-t * 3.2f);
            v.ph += f * dt;
            float saw = 2.f * ((float)v.ph - std::floor((float)v.ph)) - 1.f;
            s = std::tanh(saw * 2.f) * std::exp(-t * 7.f) * 0.5f;
            break; }
        case V_PICK: {
            float f = t < 0.1f ? v.f : v.f * 1.5f;
            v.ph += f * dt;
            s = std::sin(TWO_PI * (float)v.ph) * std::exp(-t * 9.f);
            break; }
        case V_STEP: {
            v.ph += v.f * dt;
            v.lp += 0.2f * (noise() - v.lp);
            s = (std::sin(TWO_PI * (float)v.ph) * 0.8f + v.lp) * std::exp(-t * 38.f);
            break; }
        case V_CRACKLE: {
            float gate = (rnd() < 0.015f) ? 1.f : 0.f;
            v.tm[0] = v.tm[0] * 0.995f + gate;
            s = noise() * std::fmin(v.tm[0], 1.f) * (1.f - t / v.dur);
            break; }
        case V_SCRAPE: {
            v.ph += v.f * (1.f + 0.3f * std::sin(t * 6.f)) * dt;
            float saw = 2.f * ((float)v.ph - std::floor((float)v.ph)) - 1.f;
            s = (saw * 0.4f + noise() * 0.5f) * std::sin(3.14159265f * t / v.dur);
            s = v.s1.bp(s, 320.f, 1.2f, sr_);
            break; }
        default: break;
        }
        return s * v.amp;
    }

    // ----- main render ------------------------------------------------------
    uint64_t clock_ = 0;
    double ph_[6] = {0, 0, 0, 0, 0, 0};
    float airLp_ = 0, rumLp_ = 0;
    float tension_ = 0, tensionTarget_ = 0;
    int depth_ = 0;
    bool muted_ = false;

    void render(float* out, int frames) {
        for (int n = 0; n < frames; ++n) {
            ++clock_;
            if ((clock_ & 255) == 0) tension_ += (tensionTarget_ - tension_) * 0.01f;
            schedule();

            const float t = (float)clock_ / sr_;
            // ---- drone pad: A1, E2, A2, C3 with independent slow swells ----
            const float detune = 1.f + 0.0015f * (float)depth_;
            static const float freqs[6] = {55.f, 82.41f, 110.f, 130.81f, 164.81f, 27.5f};
            float pad = 0.f;
            for (int i = 0; i < 6; ++i) {
                ph_[i] += freqs[i] * detune * (1.f + 0.001f * std::sin(t * 0.13f * (i + 1))) / sr_;
                if (ph_[i] > 1e6) ph_[i] -= 1e6;
                float swell = 0.5f + 0.5f * std::sin(6.2831853f * (0.021f + 0.007f * i) * t + i * 1.7f);
                float tone = std::sin(6.2831853f * (float)ph_[i]);
                tone += 0.25f * std::sin(12.566371f * (float)ph_[i]);   // a little body
                static const float gain[6] = {0.55f, 0.35f, 0.22f, 0.12f, 0.06f, 0.5f};
                pad += tone * swell * gain[i];
            }
            pad *= 0.11f * (1.f + 0.6f * tension_);

            // ---- air + rumble ----------------------------------------------
            float w = noise();
            airLp_ += 0.04f * (w - airLp_);
            rumLp_ += 0.004f * (w - rumLp_);
            float air = airLp_ * (0.55f + 0.45f * std::sin(t * 0.7f)) * 0.30f;
            float rum = rumLp_ * 2.8f * (0.6f + 0.4f * std::sin(t * 0.23f));

            float dry = pad + air * 0.5f + rum * 0.4f;
            float L = dry, R = dry;
            float sendL = 0.f, sendR = 0.f;

            // ---- voices ----------------------------------------------------
            for (Voice& v : voices_) {
                if (v.type == V_NONE) continue;
                float s = voiceSample(v);
                float ang = (v.pan + 1.f) * 0.7853982f;
                float l = s * std::cos(ang), r = s * std::sin(ang);
                bool ambientFar = (v.type == V_DRIP || v.type == V_TINK || v.type == V_CHAIN ||
                                   v.type == V_MOAN || v.type == V_COUGH || v.type == V_LUTE ||
                                   v.type == V_CRACKLE);
                L += l; R += r;
                float send = ambientFar ? 0.7f : 0.25f;
                sendL += l * send; sendR += r * send;
            }

            // ---- cave reverb -----------------------------------------------
            float wl = 0.f, wr = 0.f;
            for (int i = 0; i < 4; ++i) {
                wl += combL_[i].run(sendL + pad * 0.1f, 0.86f, 0.35f);
                wr += combR_[i].run(sendR + pad * 0.1f, 0.86f, 0.35f);
            }
            wl *= 0.28f; wr *= 0.28f;
            for (int i = 0; i < 2; ++i) { wl = apL_[i].run(wl); wr = apR_[i].run(wr); }
            L += wl * 0.9f; R += wr * 0.9f;

            float master = muted_ ? 0.f : 1.25f;
            out[n * 2]     = std::tanh(L * master);
            out[n * 2 + 1] = std::tanh(R * master);
        }
    }

    static void callback(void* ud, Uint8* stream, int len) {
        Audio* a = static_cast<Audio*>(ud);
        a->render(reinterpret_cast<float*>(stream), len / (int)(sizeof(float) * 2));
    }

    SDL_AudioDeviceID dev_ = 0;
    float sr_ = 44100.f;
};
