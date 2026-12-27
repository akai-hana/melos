/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Deterministic offline bake tool for the default Melos demo score.
 * Emits interleaved stereo 16-bit PCM WAV (or 32-bit float WAV with --float).
 * FLAC is intentionally not linked into the core; convert the WAV with:
 *   flac --best --keep-foreign-metadata baked.wav
 */
#include "mel.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put_u16(FILE *f, uint16_t v) {
    unsigned char b[2] = {(unsigned char)(v & 0xffu), (unsigned char)(v >> 8)};
    fwrite(b, 1, 2, f);
}

static void put_u32(FILE *f, uint32_t v) {
    unsigned char b[4] = {(unsigned char)(v & 0xffu),
                          (unsigned char)((v >> 8) & 0xffu),
                          (unsigned char)((v >> 16) & 0xffu),
                          (unsigned char)((v >> 24) & 0xffu)};
    fwrite(b, 1, 4, f);
}

static int write_wav(const char *path, uint32_t rate, uint32_t frames,
                     const float *interleaved, int use_float) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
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
    for (uint32_t i = 0; i < frames * channels; ++i) {
        float s = interleaved[i];
        if (!isfinite(s)) s = 0.0f;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        if (use_float) {
            uint32_t bitsv;
            memcpy(&bitsv, &s, 4);
            put_u32(f, bitsv);
        } else {
            int32_t q = (int32_t)lrintf(s * 32767.0f);
            if (q > 32767) q = 32767;
            if (q < -32768) q = -32768;
            put_u16(f, (uint16_t)(int16_t)q);
        }
    }
    int ok = ferror(f) == 0;
    if (fclose(f) != 0) ok = 0;
    return ok;
}

static int configure_demo(mel_runtime *rt, uint32_t seed) {
    mel_patch bass;
    mel_patch_default(&bass);
    bass.id = 1;
    bass.kind = MEL_PATCH_MODAL;
    bass.flags = MEL_PATCH_FLAG_MUSIC;
    bass.partial_count = 2;
    bass.base_freq = 55.0f;
    bass.duration_s = 1.2f;
    bass.gain = 0.28f;
    bass.decay = 0.8f;
    bass.seed = seed + 1u;
    if (mel_runtime_register_patch(rt, &bass) != MEL_OK) return 0;

    mel_patch arp;
    mel_patch_default(&arp);
    arp.id = 2;
    arp.kind = MEL_PATCH_TONE;
    arp.flags = MEL_PATCH_FLAG_MUSIC;
    arp.base_freq = 220.0f;
    arp.duration_s = 0.22f;
    arp.gain = 0.18f;
    arp.brightness = 0.55f;
    arp.ratio = 2.0f;
    arp.seed = seed + 2u;
    if (mel_runtime_register_patch(rt, &arp) != MEL_OK) return 0;

    mel_patch pad;
    mel_patch_default(&pad);
    pad.id = 3;
    pad.kind = MEL_PATCH_TONE;
    pad.flags = MEL_PATCH_FLAG_MUSIC;
    pad.base_freq = 110.0f;
    pad.duration_s = 2.4f;
    pad.attack_s = 0.35f;
    pad.gain = 0.12f;
    pad.brightness = 0.25f;
    pad.ratio = 1.0f;
    pad.seed = seed + 3u;
    if (mel_runtime_register_patch(rt, &pad) != MEL_OK) return 0;

    mel_patch perc;
    mel_patch_default(&perc);
    perc.id = 4;
    perc.kind = MEL_PATCH_NOISE;
    perc.flags = MEL_PATCH_FLAG_MUSIC;
    perc.base_freq = 1800.0f;
    perc.duration_s = 0.08f;
    perc.gain = 0.15f;
    perc.decay = 1.5f;
    perc.seed = seed + 4u;
    if (mel_runtime_register_patch(rt, &perc) != MEL_OK) return 0;

    mel_layer_config layers[4];
    memset(layers, 0, sizeof(layers));
    layers[0].patch_id = 1;
    layers[0].role = MEL_LAYER_BASS;
    layers[0].step_mask = 0x1111u;
    layers[0].steps = 16;
    layers[0].gain = 0.9f;
    layers[0].base_freq = 55.0f;
    layers[0].min_energy = 0.0f;
    layers[1].patch_id = 2;
    layers[1].role = MEL_LAYER_ARP;
    layers[1].step_mask = 0x5555u;
    layers[1].steps = 16;
    layers[1].gain = 0.85f;
    layers[1].base_freq = 220.0f;
    layers[1].min_energy = 0.25f;
    layers[2].patch_id = 3;
    layers[2].role = MEL_LAYER_PAD;
    layers[2].step_mask = 0x0001u;
    layers[2].steps = 16;
    layers[2].gain = 0.8f;
    layers[2].base_freq = 110.0f;
    layers[2].min_energy = 0.1f;
    layers[3].patch_id = 4;
    layers[3].role = MEL_LAYER_PERC;
    layers[3].step_mask = 0x8888u;
    layers[3].steps = 16;
    layers[3].gain = 0.7f;
    layers[3].base_freq = 1800.0f;
    layers[3].min_energy = 0.45f;
    if (mel_runtime_configure_score(rt, 128.0f, 4, 4, layers, 4) != MEL_OK)
        return 0;

    mel_effects_config fx;
    mel_effects_config_default(&fx);
    fx.delay_time_s = 0.28f;
    fx.delay_feedback = 0.32f;
    fx.delay_mix = 0.18f;
    fx.chorus_depth_s = 0.004f;
    fx.chorus_mix = 0.14f;
    fx.drive = 1.15f;
    fx.duck_depth = 0.55f;
    fx.duck_release_s = 0.35f;
    fx.music_gain = 0.9f;
    fx.sfx_gain = 1.0f;
    return mel_runtime_configure_effects(rt, &fx) == MEL_OK;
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
            long v = strtol(argv[++i], NULL, 10);
            if (v < 8000 || v > 192000) {
                usage();
                return 2;
            }
            rate = (uint32_t)v;
        } else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = strtod(argv[++i], NULL);
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--float") == 0) {
            use_float = 1;
        } else {
            usage();
            return 2;
        }
    }
    if (!out_path || !(seconds > 0.0) || seconds > 600.0) {
        usage();
        return 2;
    }
    uint32_t frames = (uint32_t)llround(seconds * (double)rate);
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.seed = seed;
    cfg.max_voices = 32;
    cfg.sample_rate = rate;
    char err[128];
    mel_runtime *rt = mel_runtime_create(&cfg, rate, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "mel_bake: create failed: %s\n", err);
        return 1;
    }
    if (!configure_demo(rt, seed)) {
        fprintf(stderr, "mel_bake: demo configuration failed\n");
        mel_runtime_destroy(rt);
        return 1;
    }
    mel_runtime_set_control(rt, MEL_CONTROL_ENERGY, 0.75f);
    mel_runtime_set_control(rt, MEL_CONTROL_MOD_2, 0.3f);
    mel_runtime_set_control(rt, MEL_CONTROL_MOD_3, 0.6f);

    float *mix = (float *)malloc((size_t)frames * 2u * sizeof(float));
    if (!mix) {
        fprintf(stderr, "mel_bake: out of memory\n");
        mel_runtime_destroy(rt);
        return 1;
    }
    const uint32_t block = 512u;
    uint64_t index = 0;
    float block_buf[512u * 2u];
    while (index < frames) {
        uint32_t n = frames - (uint32_t)index;
        if (n > block) n = block;
        uint64_t anchor = index * 1000000000ull / rate;
        if (mel_runtime_render(rt, block_buf, n, index, anchor, 1.0f) !=
            MEL_OK) {
            fprintf(stderr, "mel_bake: render failed\n");
            free(mix);
            mel_runtime_destroy(rt);
            return 1;
        }
        memcpy(mix + (size_t)index * 2u, block_buf,
               (size_t)n * 2u * sizeof(float));
        index += n;
    }
    int ok = write_wav(out_path, rate, frames, mix, use_float);
    mel_runtime_stats stats;
    mel_runtime_get_stats(rt, &stats);
    free(mix);
    mel_runtime_destroy(rt);
    if (!ok) {
        fprintf(stderr, "mel_bake: could not write %s\n", out_path);
        return 1;
    }
    printf("mel_bake: wrote %s (%u frames, %u Hz, active_voices=%u, "
           "dropped_events=%llu)\n",
           out_path, frames, rate, stats.active_voices,
           (unsigned long long)stats.dropped_events);
    return 0;
}
