/* SPDX-License-Identifier: MPL-2.0 */
#if defined(_MSC_VER)
#define _CRT_SECURE_NO_WARNINGS
#endif
/*
 * Deterministic offline bake tool for a caller-defined Melos demo score.
 * Emits interleaved stereo 16-bit PCM WAV (or 32-bit float WAV with --float).
 * FLAC is intentionally not linked into the core; convert the WAV with:
 *   flac --best --keep-foreign-metadata baked.wav
 */
#include "mel.h"
#include "mel_effects.h"
#include "mel_score.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put_u16(FILE *f, uint16_t v) {
    unsigned char b[2] = {(unsigned char)(v & 0xffu),
                          (unsigned char)(v >> 8)};
    fwrite(b, 1, 2, f);
}

static void put_u32(FILE *f, uint32_t v) {
    unsigned char b[4] = {(unsigned char)(v & 0xffu),
                          (unsigned char)((v >> 8) & 0xffu),
                          (unsigned char)((v >> 16) & 0xffu),
                          (unsigned char)((v >> 24) & 0xffu)};
    fwrite(b, 1, 4, f);
}

static int write_wav_header(FILE *f, uint32_t rate, uint32_t frames,
                            int use_float) {
    const uint16_t channels = 2;
    const uint16_t bits = use_float ? 32 : 16;
    const uint32_t data_bytes = frames * channels * (bits / 8u);
    fwrite("RIFF", 1, 4, f);
    put_u32(f, 36u + data_bytes);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    put_u32(f, 16);
    put_u16(f, use_float ? 3u : 1u);
    put_u16(f, channels);
    put_u32(f, rate);
    put_u32(f, rate * channels * (bits / 8u));
    put_u16(f, channels * (bits / 8u));
    put_u16(f, bits);
    fwrite("data", 1, 4, f);
    put_u32(f, data_bytes);
    return ferror(f) == 0;
}

static int write_wav_samples(FILE *f, const float *interleaved,
                             size_t sample_count, int use_float) {
    for (size_t i = 0; i < sample_count; ++i) {
        float s = interleaved[i];
        if (!isfinite(s)) s = 0.0f;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        if (use_float) {
            uint32_t bits;
            memcpy(&bits, &s, 4);
            put_u32(f, bits);
        } else {
            int32_t q = (int32_t)lrintf(s * 32767.0f);
            if (q > 32767) q = 32767;
            if (q < -32768) q = -32768;
            put_u16(f, (uint16_t)(int16_t)q);
        }
    }
    return ferror(f) == 0;
}

static mel_score_step make_step(uint32_t patch_id, float velocity,
                                float pitch, float gain_scale) {
    mel_score_step step;
    memset(&step, 0, sizeof(step));
    step.patch_id = patch_id;
    step.velocity = velocity;
    step.pitch = pitch;
    step.decay_scale = 1.0f;
    step.gain_scale = gain_scale;
    return step;
}

static int register_demo_patches(mel_runtime *rt, uint32_t seed) {
    mel_patch patch;

    mel_patch_init(&patch, 1, MEL_PATCH_MODAL);
    patch.params.modal.partial_count = 2;
    patch.base_freq = 55.0f;
    patch.duration_s = 1.2f;
    patch.gain = 0.28f;
    patch.decay = 0.8f;
    patch.seed = seed + 1u;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) return 0;

    mel_patch_init(&patch, 2, MEL_PATCH_TONE);
    patch.base_freq = 220.0f;
    patch.duration_s = 0.22f;
    patch.gain = 0.18f;
    patch.brightness = 0.55f;
    patch.seed = seed + 2u;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) return 0;

    mel_patch_init(&patch, 3, MEL_PATCH_TONE);
    patch.base_freq = 110.0f;
    patch.duration_s = 2.4f;
    patch.attack_s = 0.35f;
    patch.gain = 0.12f;
    patch.brightness = 0.25f;
    patch.seed = seed + 3u;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) return 0;

    mel_patch_init(&patch, 4, MEL_PATCH_NOISE);
    patch.base_freq = 1800.0f;
    patch.duration_s = 0.08f;
    patch.gain = 0.15f;
    patch.decay = 1.5f;
    patch.seed = seed + 4u;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) return 0;

    return 1;
}

static int configure_demo_score(mel_runtime *rt) {
    mel_score_track tracks[4];
    memset(tracks, 0, sizeof(tracks));

    tracks[0].pattern_a_steps = 16;
    for (uint32_t i = 0; i < 16; i += 4)
        tracks[0].pattern_a[i] = make_step(1, 0.9f, 1.0f, 1.0f);

    tracks[1].pattern_a_steps = 16;
    tracks[1].pattern_b_steps = 16;
    tracks[1].pattern_b_every_bars = 2;
    static const float arp_pitches[8] = {
        1.0f, 1.25f, 1.5f, 2.0f, 1.5f, 1.25f, 1.0f, 0.75f
    };
    for (uint32_t i = 0; i < 16; i += 2) {
        const float pitch = arp_pitches[(i / 2u) % 8u];
        tracks[1].pattern_a[i] = make_step(2, 0.7f, pitch, 0.9f);
        tracks[1].pattern_b[i] =
            make_step(2, 0.65f, pitch * 2.0f, 0.8f);
    }

    tracks[2].pattern_a_steps = 16;
    tracks[2].pattern_a[0] = make_step(3, 0.8f, 0.5f, 1.0f);
    tracks[2].pattern_a[1] = make_step(3, 0.5f, 0.75f, 1.0f);

    tracks[3].pattern_a_steps = 16;
    tracks[3].pattern_a[12] = make_step(4, 0.7f, 1.0f, 1.0f);
    tracks[3].pattern_a[14] = make_step(4, 0.55f, 1.15f, 1.0f);

    mel_score_config score;
    mel_score_config_default(&score);
    score.bpm = 128.0f;
    score.beats_per_bar = 4;
    score.steps_per_beat = 4;
    score.tracks = tracks;
    score.track_count = 4;
    return mel_score_attach(rt, &score) == MEL_OK;
}

static mel_effects *configure_demo_effects(mel_runtime *rt, uint32_t rate) {
    mel_effects *fx = mel_effects_create(rate, NULL, 0);
    if (!fx) return NULL;
    mel_effects_config config;
    mel_effects_config_default(&config);
    config.delay_time_s = 0.28f;
    config.delay_feedback = 0.32f;
    config.delay_mix = 0.18f;
    config.chorus_depth_s = 0.004f;
    config.chorus_mix = 0.14f;
    config.drive = 1.15f;
    config.duck_depth = 0.55f;
    config.duck_release_s = 0.35f;
    if (mel_effects_configure(fx, &config) != MEL_OK ||
        mel_effects_attach(fx, rt) != MEL_OK) {
        mel_effects_destroy(fx);
        return NULL;
    }
    return fx;
}

static void usage(void) {
    fprintf(stderr,
            "usage: mel_bake --out FILE [--rate 48000] [--seconds 12] "
            "[--seed 1] [--float]\n");
}

int main(int argc, char **argv) {
    const char *out_path = NULL;
    uint32_t rate = 48000u;
    double seconds = 12.0;
    uint32_t seed = 1u;
    int use_float = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--rate") == 0 && i + 1 < argc) {
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || v < 8000 || v > 192000) {
                usage();
                return 2;
            }
            rate = (uint32_t)v;
        } else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            char *end = NULL;
            seconds = strtod(argv[++i], &end);
            if (!end || *end != '\0') {
                usage();
                return 2;
            }
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            char *end = NULL;
            unsigned long v = strtoul(argv[++i], &end, 10);
            if (!end || *end != '\0' || v > UINT32_MAX) {
                usage();
                return 2;
            }
            seed = (uint32_t)v;
        } else if (strcmp(argv[i], "--float") == 0) {
            use_float = 1;
        } else {
            usage();
            return 2;
        }
    }
    if (!out_path || !isfinite(seconds) || !(seconds > 0.0) ||
        seconds > 600.0) {
        usage();
        return 2;
    }
    const double exact_frames = seconds * (double)rate;
    if (exact_frames > (double)UINT32_MAX) {
        fprintf(stderr, "mel_bake: duration is too long\n");
        return 2;
    }
    const uint32_t frames = (uint32_t)llround(exact_frames);
    if (frames == 0u || (uint64_t)frames > (UINT32_MAX - 36u) / 4u) {
        fprintf(stderr, "mel_bake: duration is out of range\n");
        return 2;
    }

    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.seed = seed;
    cfg.sample_rate = rate;
    cfg.master_gain = 0.85f;
    char err[128];
    mel_runtime *rt = mel_runtime_create(&cfg, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "mel_bake: create failed: %s\n", err);
        return 1;
    }
    mel_effects *fx = NULL;
    FILE *out = NULL;
    int exit_code = 1;
    if (!register_demo_patches(rt, seed) || !configure_demo_score(rt)) {
        fprintf(stderr, "mel_bake: demo configuration failed\n");
        goto cleanup;
    }
    fx = configure_demo_effects(rt, rate);
    if (!fx) {
        fprintf(stderr, "mel_bake: effects configuration failed\n");
        goto cleanup;
    }

    out = fopen(out_path, "wb");
    if (!out || !write_wav_header(out, rate, frames, use_float)) {
        fprintf(stderr, "mel_bake: could not write %s\n", out_path);
        goto cleanup;
    }

    const uint32_t block = 512u;
    float block_buf[512u * 2u];
    uint64_t index = 0;
    int ok = 1;
    while (index < frames) {
        uint32_t n = frames - (uint32_t)index;
        if (n > block) n = block;
        const uint64_t anchor = index * 1000000000ull / rate;
        if (mel_runtime_render(rt, block_buf, n, index, anchor) != MEL_OK ||
            !write_wav_samples(out, block_buf, (size_t)n * 2u, use_float)) {
            ok = 0;
            break;
        }
        index += n;
    }
    if (fclose(out) != 0) ok = 0;
    out = NULL;

    mel_runtime_stats stats;
    mel_runtime_get_stats(rt, &stats);
    if (!ok) {
        fprintf(stderr, "mel_bake: could not write %s\n", out_path);
        goto cleanup;
    }
    printf("mel_bake: wrote %s (%u frames, %u Hz, active_voices=%u, "
           "dropped_events=%llu)\n",
           out_path, frames, rate, stats.active_voices,
           (unsigned long long)stats.dropped_events);
    exit_code = 0;

cleanup:
    if (out) fclose(out);
    if (fx) mel_effects_destroy(fx);
    mel_runtime_destroy(rt);
    return exit_code;
}
