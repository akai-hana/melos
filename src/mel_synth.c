/* SPDX-License-Identifier: MPL-2.0 */
/* Fixed-cost synthesis and sample-playback kernels. Allocation-free. */
#include "mel_internal.h"

#include <math.h>

static void emit_silence(mel_voice *voice, float *out_l, float *out_r) {
    voice->last_l = 0.0f;
    voice->last_r = 0.0f;
    if (out_l) *out_l = 0.0f;
    if (out_r) *out_r = 0.0f;
}

static float poly_blep(float phase, float dt) {
    if (dt <= 0.0f) return 0.0f;
    if (phase < dt) {
        const float t = phase / dt;
        return t + t - t * t - 1.0f;
    }
    if (phase > 1.0f - dt) {
        const float t = (phase - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

static float saw_sample(float phase, float dt) {
    return 2.0f * phase - 1.0f - poly_blep(phase, dt);
}

static float modal_ratio(uint32_t index, float stretch) {
    float base;
    switch (index & 3u) {
        case 0u: base = 1.0f; break;
        case 1u: base = 1.593f; break;
        case 2u: base = 2.135f; break;
        default: base = 3.317f; break;
    }
    if (index >= 4u) base *= (float)(1u + index / 4u);
    return 1.0f + (base - 1.0f) * (0.65f + stretch * 0.7f);
}

static float voice_envelope(const mel_voice *voice) {
    if (voice->age_s < 0.0f || voice->age_s >= voice->duration_s) return 0.0f;
    const float attack = voice->attack_s > 0.000001f ? voice->attack_s
                                                     : 0.000001f;
    float env = voice->age_s < attack ? voice->age_s / attack : 1.0f;
    const float decay = voice->decay > 0.01f ? voice->decay : 0.01f;
    env *= expf(-voice->age_s * decay);
    const float remain = voice->duration_s - voice->age_s;
    if (remain < 0.004f) env *= remain * 250.0f;
    return env > 0.0f ? env : 0.0f;
}

static void wrap_sample_pos(mel_voice *voice, const mel_sample *sample,
                            uint32_t loop_end, float origin) {
    const float span = (float)(loop_end - sample->loop_start);
    voice->sample_pos = (float)sample->loop_start +
        fmodf(voice->sample_pos - origin, span);
}

static int render_sample_voice(mel_voice *voice, const mel_sample *sample,
                               float rate, float *left, float *right) {
    if (!(sample && sample->samples && sample->frames > 0 &&
          (sample->channels == 1 || sample->channels == 2))) {
        return 1;
    }
    if (voice->sample_pos < 0.0f) voice->sample_pos = 0.0f;
    const uint32_t loop_end = sample->loop_end > sample->loop_start
        ? sample->loop_end : sample->frames;
    const int looping = sample->loop && sample->loop_start < loop_end;
    if (looping && voice->sample_pos >= (float)loop_end)
        wrap_sample_pos(voice, sample, loop_end,
                        (float)sample->loop_start);
    uint32_t idx = (uint32_t)voice->sample_pos;
    if (idx >= sample->frames) {
        if (!looping) {
            voice->age_s = voice->duration_s;
            return 0;
        }
        wrap_sample_pos(voice, sample, loop_end,
                        (float)sample->loop_start);
        idx = (uint32_t)voice->sample_pos;
    }
    const uint32_t idx2 = looping && idx + 1u >= loop_end
        ? sample->loop_start
        : (idx + 1u < sample->frames ? idx + 1u : idx);
    const float frac = voice->sample_pos - (float)idx;
    const uint32_t ch = sample->channels;
    const float s0 = sample->samples[(size_t)idx * ch];
    const float s1 = sample->samples[(size_t)idx2 * ch];
    const float value = s0 + (s1 - s0) * frac;
    const float right_raw = ch == 2
        ? sample->samples[(size_t)idx * 2u + 1u] +
          (sample->samples[(size_t)idx2 * 2u + 1u] -
           sample->samples[(size_t)idx * 2u + 1u]) * frac
        : value;
    const float rate_ratio = ((float)sample->sample_rate / rate) *
                             (voice->pitch > 0.01f ? voice->pitch : 1.0f);
    voice->sample_pos += rate_ratio > 0.0f ? rate_ratio : 1.0f;
    if (looping && voice->sample_pos >= (float)loop_end)
        wrap_sample_pos(voice, sample, loop_end, (float)loop_end);
    *left = value;
    *right = right_raw;
    return 1;
}

static float render_modal_voice(mel_voice *voice, float base,
                                float nyquist, float dt) {
    const uint32_t partials = voice->partial_count > MEL_MAX_PARTIALS
        ? MEL_MAX_PARTIALS : (voice->partial_count ? voice->partial_count : 1u);
    const float brightness = mel_clampf(voice->brightness, 0.0f, 1.0f);
    float left = 0.0f;
    for (uint32_t i = 0; i < partials; ++i) {
        const float ratio = modal_ratio(i, voice->stretch);
        float freq = base * ratio * voice->pitch;
        if (freq > nyquist) freq = nyquist;
        if (freq < 8.0f) freq = 8.0f;
        voice->phase[i] += freq * dt;
        if (voice->phase[i] >= 1.0f) voice->phase[i] -= 1.0f;
        const float partial_gain = (i == 0 ? 1.0f
            : (0.55f - 0.08f * (float)i) * (0.35f + 0.65f * brightness));
        const float partial_decay = expf(-voice->age_s *
            (voice->decay * (1.0f + 0.55f * (float)i)));
        left += sinf(MEL_TWO_PI * voice->phase[i]) *
                partial_gain * partial_decay;
    }
    return left;
}

static float render_transient_voice(mel_voice *voice, float base,
                                    float nyquist, float dt) {
    const float age = voice->age_s;
    const float u = mel_clampf(age / voice->duration_s, 0.0f, 1.0f);
    const float sweep = base * (1.0f - voice->sweep * u);
    voice->phase[0] += mel_clampf(sweep * voice->pitch, 8.0f, nyquist) * dt;
    if (voice->phase[0] >= 1.0f) voice->phase[0] -= 1.0f;
    const float thunk = sinf(MEL_TWO_PI * voice->phase[0]) *
                        expf(-age * (12.0f + voice->decay));
    const float shimmer = voice->shimmer;
    const float hi1 = sinf((float)(2.0 * MEL_PI * 1320.0 * age)) *
                      expf(-age * 42.0f) * 0.34f * shimmer;
    const float hi2 = sinf((float)(2.0 * MEL_PI * 2093.0 * age)) *
                      expf(-age * 58.0f) * 0.18f * shimmer;
    const float click = mel_rand(&voice->rng) * expf(-age * 95.0f) * 0.30f;
    return thunk * 0.82f + hi1 + hi2 + click;
}

static float render_fm_voice(mel_voice *voice, float base, float nyquist,
                             float dt) {
    const float u = mel_clampf(voice->age_s / voice->duration_s, 0.0f, 1.0f);
    const float sweep = 1.0f - 0.55f * u;
    const float carrier_f = base * sweep * voice->pitch;
    const float mod_f = carrier_f * (1.0f + voice->ratio * 0.35f);
    voice->phase[0] += mel_clampf(carrier_f, 8.0f, nyquist) * dt;
    voice->phase[1] += mel_clampf(mod_f, 8.0f, nyquist) * dt;
    if (voice->phase[0] >= 1.0f) voice->phase[0] -= 1.0f;
    if (voice->phase[1] >= 1.0f) voice->phase[1] -= 1.0f;
    const float mod = sinf(MEL_TWO_PI * voice->phase[1]);
    const float carrier = sinf(MEL_TWO_PI * voice->phase[0] +
                               voice->index * mod);
    const float grit = mel_rand(&voice->rng) * 0.08f;
    return (carrier + grit) * 1.15f;
}

static float render_noise_voice(mel_voice *voice) {
    const float n = mel_rand(&voice->rng);
    const float cutoff = 0.04f +
        0.55f * mel_clampf(voice->brightness, 0.0f, 1.0f);
    voice->filter_state += (n - voice->filter_state) * cutoff;
    return voice->filter_state * 1.35f;
}

static void render_custom_voice(mel_voice *voice, float rate, float dt,
                                float *left, float *right) {
    if (!voice->generator) return;
    voice->generator(voice->generator_user, voice->generator_state,
                     voice->age_s, dt, rate, voice->pitch,
                     voice->velocity, left, right);
}

static float render_tone_voice(mel_voice *voice, float base, float nyquist,
                               float rate) {
    const float freq = mel_clampf(base * voice->pitch, 8.0f, nyquist);
    const float dt_phase = freq / rate;
    voice->phase[0] += dt_phase;
    if (voice->phase[0] >= 1.0f) voice->phase[0] -= 1.0f;
    float osc = sinf(MEL_TWO_PI * voice->phase[0]);
    if (voice->brightness > 0.5f)
        osc = 0.55f * osc + 0.45f * saw_sample(voice->phase[0], dt_phase);
    const float cutoff = 0.015f +
        0.35f * mel_clampf(voice->brightness, 0.0f, 1.0f);
    voice->filter_state += (osc - voice->filter_state) * cutoff;
    return voice->filter_state;
}

void mel_voice_sample(mel_voice *voice, const mel_sample *sample,
                      uint32_t sample_rate, float dt, float *out_l,
                      float *out_r) {
    const float rate = sample_rate > 0 ? (float)sample_rate : 48000.0f;
    const float env = voice_envelope(voice);
    if (env <= 0.0f) {
        emit_silence(voice, out_l, out_r);
        return;
    }

    const float base = voice->base_freq > 1.0f ? voice->base_freq : 1.0f;
    const float nyquist = rate * 0.45f;
    const float scale = env * voice->gain * voice->velocity;
    float left = 0.0f;
    float right = 0.0f;

    switch (voice->kind) {
        case MEL_PATCH_SAMPLE:
            if (!render_sample_voice(voice, sample, rate, &left, &right)) {
                emit_silence(voice, out_l, out_r);
                return;
            }
            break;
        case MEL_PATCH_MODAL:
            left = render_modal_voice(voice, base, nyquist, dt);
            right = left;
            break;
        case MEL_PATCH_TRANSIENT:
            left = render_transient_voice(voice, base, nyquist, dt);
            right = left;
            break;
        case MEL_PATCH_FM:
            left = render_fm_voice(voice, base, nyquist, dt);
            right = left;
            break;
        case MEL_PATCH_NOISE:
            left = render_noise_voice(voice);
            right = left;
            break;
        case MEL_PATCH_CUSTOM:
            render_custom_voice(voice, rate, dt, &left, &right);
            break;
        case MEL_PATCH_TONE:
        default:
            left = render_tone_voice(voice, base, nyquist, rate);
            right = left;
            break;
    }

    left = mel_sanitize(left * scale);
    right = mel_sanitize(right * scale);
    voice->last_l = left;
    voice->last_r = right;
    if (out_l) *out_l = left;
    if (out_r) *out_r = right;
}
