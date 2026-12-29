/* SPDX-License-Identifier: MPL-2.0 */
/* Optional post-mix effects chain: chorus, delay, duck, drive, compressor. */
#include "mel_effects.h"
#include "mel_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MEL_CHORUS_MAX_SAMPLES 4096u

#define MEL_DEFAULT_DELAY_TIME_S 0.18f
#define MEL_DEFAULT_DELAY_FEEDBACK 0.25f
#define MEL_DEFAULT_DELAY_MIX 0.0f
#define MEL_DEFAULT_CHORUS_DEPTH_S 0.0f
#define MEL_DEFAULT_CHORUS_MIX 0.0f
#define MEL_DEFAULT_DRIVE 1.0f
#define MEL_DEFAULT_COMPRESSOR_THRESHOLD 0.0f
#define MEL_DEFAULT_COMPRESSOR_RATIO 4.0f
#define MEL_DEFAULT_DUCK_DEPTH 0.0f
#define MEL_DEFAULT_DUCK_RELEASE_S 0.16f

struct mel_effects {
    uint32_t sample_rate;
    mel_runtime *runtime;
    int attached;
    mel_effects_config config;
    float *stage_buffers;
    float *delay_l;
    float *delay_r;
    uint32_t delay_cap;
    uint32_t delay_pos;
    float *chorus_l;
    float *chorus_r;
    uint32_t chorus_cap;
    uint32_t chorus_pos;
    float chorus_phase;
    float comp_env;
    float duck_amount;
    float duck_release_s;
    uint32_t duck_seq_local;
    _Atomic uint32_t duck_request_depth;
    _Atomic uint32_t duck_request_release;
    _Atomic uint32_t duck_seq;
    atomic_flag duck_writer_lock;
};

static size_t stage_buffer_floats(const mel_effects *effects) {
    return ((size_t)effects->delay_cap * 2u +
            (size_t)effects->chorus_cap * 2u);
}

void mel_effects_config_default(mel_effects_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->delay_time_s = MEL_DEFAULT_DELAY_TIME_S;
    config->delay_feedback = MEL_DEFAULT_DELAY_FEEDBACK;
    config->delay_mix = MEL_DEFAULT_DELAY_MIX;
    config->chorus_depth_s = MEL_DEFAULT_CHORUS_DEPTH_S;
    config->chorus_mix = MEL_DEFAULT_CHORUS_MIX;
    config->drive = MEL_DEFAULT_DRIVE;
    config->compressor_threshold = MEL_DEFAULT_COMPRESSOR_THRESHOLD;
    config->compressor_ratio = MEL_DEFAULT_COMPRESSOR_RATIO;
    config->duck_depth = MEL_DEFAULT_DUCK_DEPTH;
    config->duck_release_s = MEL_DEFAULT_DUCK_RELEASE_S;
}

mel_effects *mel_effects_create(uint32_t sample_rate, char *err,
                                size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (sample_rate < MEL_SAMPLE_RATE_MIN ||
        sample_rate > MEL_SAMPLE_RATE_MAX) {
        mel_set_error(err, err_cap, "mel: invalid config: sample_rate");
        return NULL;
    }
    mel_effects *effects = (mel_effects *)calloc(1, sizeof(*effects));
    if (!effects) {
        mel_set_error(err, err_cap, "mel: out of memory");
        return NULL;
    }
    effects->sample_rate = sample_rate;
    effects->delay_cap = sample_rate;
    /* Chorus reads up to 1 + depth samples back, with depth capped at the
     * documented 0.02 s at every supported sample rate. */
    const uint32_t max_depth_samples = (sample_rate + 49u) / 50u;
    uint32_t chorus_cap = max_depth_samples * 2u + 4u;
    if (chorus_cap < MEL_CHORUS_MAX_SAMPLES)
        chorus_cap = MEL_CHORUS_MAX_SAMPLES;
    effects->chorus_cap = chorus_cap;
    effects->stage_buffers = (float *)calloc(stage_buffer_floats(effects),
                                             sizeof(float));
    if (!effects->stage_buffers) {
        free(effects);
        mel_set_error(err, err_cap, "mel: out of memory");
        return NULL;
    }
    effects->delay_l = effects->stage_buffers;
    effects->delay_r = effects->delay_l + effects->delay_cap;
    effects->chorus_l = effects->delay_r + effects->delay_cap;
    effects->chorus_r = effects->chorus_l + effects->chorus_cap;
    mel_effects_config_default(&effects->config);
    effects->duck_release_s = effects->config.duck_release_s;
    atomic_init(&effects->duck_request_depth, mel_float_bits(0.0f));
    atomic_init(&effects->duck_request_release, mel_float_bits(0.0f));
    atomic_init(&effects->duck_seq, 0u);
    atomic_flag_clear_explicit(&effects->duck_writer_lock,
                               memory_order_relaxed);
    return effects;
}

void mel_effects_destroy(mel_effects *effects) {
    if (!effects) return;
    mel_effects_detach(effects);
    free(effects->stage_buffers);
    free(effects);
}

static float sanitize_clamp(float value, float fallback, float lo, float hi) {
    if (!mel_isfinite(value)) value = fallback;
    return mel_clampf(value, lo, hi);
}

int mel_effects_configure(mel_effects *effects,
                          const mel_effects_config *config) {
    if (!effects || !config) return MEL_ERR_INVALID;
    mel_effects_config clean = *config;
    clean.delay_time_s = sanitize_clamp(clean.delay_time_s,
                                        MEL_DEFAULT_DELAY_TIME_S, 0.0f, 1.0f);
    clean.delay_feedback = sanitize_clamp(clean.delay_feedback,
                                          MEL_DEFAULT_DELAY_FEEDBACK, 0.0f,
                                          0.95f);
    clean.delay_mix = sanitize_clamp(clean.delay_mix,
                                     MEL_DEFAULT_DELAY_MIX, 0.0f, 1.0f);
    clean.chorus_depth_s = sanitize_clamp(clean.chorus_depth_s,
                                          MEL_DEFAULT_CHORUS_DEPTH_S, 0.0f,
                                          0.02f);
    clean.chorus_mix = sanitize_clamp(clean.chorus_mix,
                                      MEL_DEFAULT_CHORUS_MIX, 0.0f, 1.0f);
    clean.drive = sanitize_clamp(clean.drive, MEL_DEFAULT_DRIVE, 1.0f, 8.0f);
    clean.compressor_threshold = sanitize_clamp(
        clean.compressor_threshold, MEL_DEFAULT_COMPRESSOR_THRESHOLD,
        0.0f, 4.0f);
    clean.compressor_ratio = sanitize_clamp(clean.compressor_ratio,
                                            MEL_DEFAULT_COMPRESSOR_RATIO, 1.0f,
                                            20.0f);
    clean.duck_depth = sanitize_clamp(clean.duck_depth,
                                      MEL_DEFAULT_DUCK_DEPTH, 0.0f, 1.0f);
    clean.duck_release_s = sanitize_clamp(clean.duck_release_s,
                                          MEL_DEFAULT_DUCK_RELEASE_S, 0.005f,
                                          5.0f);
    effects->config = clean;
    effects->delay_pos = 0;
    effects->chorus_pos = 0;
    effects->chorus_phase = 0.0f;
    effects->comp_env = 0.0f;
    effects->duck_amount = 0.0f;
    effects->duck_release_s = clean.duck_release_s;
    effects->duck_seq_local = atomic_load_explicit(&effects->duck_seq,
                                                    memory_order_acquire);
    memset(effects->stage_buffers, 0,
           stage_buffer_floats(effects) * sizeof(float));
    return MEL_OK;
}

void mel_effects_duck(mel_effects *effects, float depth, float seconds) {
    if (!effects) return;
    if (!mel_isfinite(depth)) depth = 0.0f;
    if (!mel_isfinite(seconds)) seconds = 0.0f;
    depth = mel_clampf(depth, 0.0f, 1.0f);
    if (seconds != 0.0f) seconds = mel_clampf(seconds, 0.005f, 5.0f);
    while (atomic_flag_test_and_set_explicit(&effects->duck_writer_lock,
                                             memory_order_acquire)) {
    }
    const uint32_t sequence = atomic_load_explicit(&effects->duck_seq,
                                                   memory_order_relaxed);
    atomic_store_explicit(&effects->duck_seq, sequence + 1u,
                          memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    atomic_store_explicit(&effects->duck_request_depth, mel_float_bits(depth),
                          memory_order_relaxed);
    atomic_store_explicit(&effects->duck_request_release,
                          mel_float_bits(seconds), memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    atomic_store_explicit(&effects->duck_seq, sequence + 2u,
                          memory_order_release);
    atomic_flag_clear_explicit(&effects->duck_writer_lock,
                               memory_order_release);
}

static float chorus_read(const float *buffer, uint32_t cap, float pos,
                         float delay) {
    float read = pos - delay;
    if (read < 0.0f) read += (float)cap;
    if (read >= (float)cap) read -= (float)cap;
    uint32_t i0 = (uint32_t)read;
    if (i0 >= cap) i0 = 0;
    const uint32_t i1 = i0 + 1u < cap ? i0 + 1u : 0u;
    const float frac = read - (float)i0;
    return buffer[i0] + (buffer[i1] - buffer[i0]) * frac;
}

static void stage_chorus(mel_effects *effects, float *stereo, uint32_t frames,
                         float dt) {
    const mel_effects_config *cfg = &effects->config;
    if (cfg->chorus_depth_s <= 0.0f || cfg->chorus_mix <= 0.0f) return;
    const uint32_t cap = effects->chorus_cap;
    float depth_samples = cfg->chorus_depth_s * (float)effects->sample_rate;
    if (depth_samples > (float)(cap / 2u - 2u))
        depth_samples = (float)(cap / 2u - 2u);
    if (depth_samples < 1.0f) depth_samples = 1.0f;
    float *p = stereo;
    for (uint32_t i = 0; i < frames; ++i, p += 2) {
        float l = mel_sanitize(p[0]);
        float r = mel_sanitize(p[1]);
        effects->chorus_phase += 0.25f * dt;
        if (effects->chorus_phase >= 1.0f) effects->chorus_phase -= 1.0f;
        const float lfo_l = 0.5f + 0.5f * sinf(
            MEL_TWO_PI * effects->chorus_phase);
        const float lfo_r = 0.5f + 0.5f * sinf(
            MEL_TWO_PI * (effects->chorus_phase + 0.25f));
        const float dl = 1.0f + lfo_l * depth_samples;
        const float dr = 1.0f + lfo_r * depth_samples;
        const float wet_l = chorus_read(effects->chorus_l, cap,
                                        (float)effects->chorus_pos, dl);
        const float wet_r = chorus_read(effects->chorus_r, cap,
                                        (float)effects->chorus_pos, dr);
        effects->chorus_l[effects->chorus_pos] = l;
        effects->chorus_r[effects->chorus_pos] = r;
        effects->chorus_pos = (effects->chorus_pos + 1u) % cap;
        const float mix = cfg->chorus_mix;
        l = l * (1.0f - mix) + wet_l * mix;
        r = r * (1.0f - mix) + wet_r * mix;
        p[0] = mel_sanitize(l);
        p[1] = mel_sanitize(r);
    }
}

static void stage_delay(mel_effects *effects, float *stereo, uint32_t frames) {
    const mel_effects_config *cfg = &effects->config;
    if (cfg->delay_time_s <= 0.0f || cfg->delay_mix <= 0.0f)
        return;
    const uint32_t cap = effects->delay_cap;
    if (cap <= 1u) return;
    uint32_t delay_samples = (uint32_t)(cfg->delay_time_s *
                                        (float)effects->sample_rate + 0.5f);
    if (delay_samples < 1u) delay_samples = 1u;
    if (delay_samples >= cap) delay_samples = cap - 1u;
    float *p = stereo;
    for (uint32_t i = 0; i < frames; ++i, p += 2) {
        float l = mel_sanitize(p[0]);
        float r = mel_sanitize(p[1]);
        const uint32_t read_pos =
            (effects->delay_pos + cap - delay_samples) % cap;
        const float dl = effects->delay_l[read_pos];
        const float dr = effects->delay_r[read_pos];
        effects->delay_l[effects->delay_pos] =
            mel_sanitize(l + dl * cfg->delay_feedback);
        effects->delay_r[effects->delay_pos] =
            mel_sanitize(r + dr * cfg->delay_feedback);
        effects->delay_pos = (effects->delay_pos + 1u) % cap;
        l = mel_sanitize(l + dl * cfg->delay_mix);
        r = mel_sanitize(r + dr * cfg->delay_mix);
        p[0] = l;
        p[1] = r;
    }
}

static int read_duck_request(mel_effects *effects, float *depth_out,
                             float *seconds_out) {
    for (;;) {
        const uint32_t sequence = atomic_load_explicit(&effects->duck_seq,
                                                       memory_order_acquire);
        if (sequence == effects->duck_seq_local) return 0;
        if (sequence & 1u) continue;
        const uint32_t depth_bits = atomic_load_explicit(
            &effects->duck_request_depth, memory_order_relaxed);
        const uint32_t seconds_bits = atomic_load_explicit(
            &effects->duck_request_release, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&effects->duck_seq, memory_order_acquire) !=
            sequence)
            continue;
        *depth_out = mel_bits_float(depth_bits);
        *seconds_out = mel_bits_float(seconds_bits);
        effects->duck_seq_local = sequence;
        return 1;
    }
}

static void stage_duck(mel_effects *effects, float *stereo, uint32_t frames,
                       float dt) {
    const mel_effects_config *cfg = &effects->config;
    if (cfg->duck_depth <= 0.0f) return;
    float depth = 0.0f;
    float seconds = 0.0f;
    if (read_duck_request(effects, &depth, &seconds)) {
        float release = seconds;
        if (!mel_isfinite(release) || release <= 0.0f)
            release = cfg->duck_release_s;
        release = mel_clampf(release, 0.005f, 5.0f);
        if (depth > effects->duck_amount) effects->duck_amount = depth;
        effects->duck_release_s = release;
    }
    if (effects->duck_amount <= 0.0f) return;
    const float release = effects->duck_release_s > 0.001f
        ? effects->duck_release_s : 0.001f;
    float *p = stereo;
    for (uint32_t i = 0; i < frames; ++i, p += 2) {
        effects->duck_amount *= expf(-dt / release);
        if (effects->duck_amount < 0.00001f) effects->duck_amount = 0.0f;
        const float attenuation =
            1.0f - effects->duck_amount * cfg->duck_depth;
        p[0] = mel_sanitize(p[0] * attenuation);
        p[1] = mel_sanitize(p[1] * attenuation);
    }
}

static void stage_drive(mel_effects *effects, float *stereo, uint32_t frames) {
    const float drive = effects->config.drive;
    if (drive <= 1.0001f) return;
    const float norm = tanhf(drive);
    if (!(norm > 0.0f)) return;
    float *p = stereo;
    for (uint32_t i = 0; i < frames; ++i, p += 2) {
        const float l = mel_sanitize(p[0]);
        const float r = mel_sanitize(p[1]);
        p[0] = mel_sanitize(tanhf(l * drive) / norm);
        p[1] = mel_sanitize(tanhf(r * drive) / norm);
    }
}

static void stage_compressor(mel_effects *effects, float *stereo,
                             uint32_t frames, float dt) {
    const mel_effects_config *cfg = &effects->config;
    if (cfg->compressor_ratio <= 1.0001f ||
        cfg->compressor_threshold <= 0.0f)
        return;
    const float env_coeff = 1.0f - expf(-dt / 0.01f);
    float *p = stereo;
    for (uint32_t i = 0; i < frames; ++i, p += 2) {
        float l = mel_sanitize(p[0]);
        float r = mel_sanitize(p[1]);
        const float env = fmaxf(fabsf(l), fabsf(r));
        effects->comp_env += (env - effects->comp_env) * env_coeff;
        if (effects->comp_env > cfg->compressor_threshold &&
            effects->comp_env > 0.0f) {
            const float compressed = cfg->compressor_threshold +
                (effects->comp_env - cfg->compressor_threshold) /
                cfg->compressor_ratio;
            const float gain_red = compressed / effects->comp_env;
            l *= gain_red;
            r *= gain_red;
        }
        p[0] = mel_sanitize(l);
        p[1] = mel_sanitize(r);
    }
}

static void effects_process(void *user, float *stereo, uint32_t frames,
                            uint32_t sample_rate, uint64_t frame_index) {
    (void)frame_index;
    mel_effects *effects = (mel_effects *)user;
    if (!effects || !stereo || frames == 0) return;
    const float dt = 1.0f / (float)sample_rate;
    stage_chorus(effects, stereo, frames, dt);
    stage_delay(effects, stereo, frames);
    stage_duck(effects, stereo, frames, dt);
    stage_drive(effects, stereo, frames);
    stage_compressor(effects, stereo, frames, dt);
    for (size_t i = 0; i < (size_t)frames * 2u; ++i)
        stereo[i] = mel_sanitize(stereo[i]);
}

int mel_effects_attach(mel_effects *effects, mel_runtime *runtime) {
    if (!effects || !runtime) return MEL_ERR_INVALID;
    if (mel_runtime_sample_rate(runtime) != effects->sample_rate)
        return MEL_ERR_INVALID;
    if (effects->attached && effects->runtime != runtime)
        mel_effects_detach(effects);
    effects->runtime = runtime;
    effects->attached = 1;
    mel_runtime_set_post_process(runtime, effects_process, effects);
    return MEL_OK;
}

void mel_effects_detach(mel_effects *effects) {
    if (!effects) return;
    if (effects->attached && effects->runtime &&
        effects->runtime->post_fn == effects_process &&
        effects->runtime->post_user == effects) {
        mel_runtime_set_post_process(effects->runtime, NULL, NULL);
    }
    effects->attached = 0;
    effects->runtime = NULL;
}
