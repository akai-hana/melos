/* SPDX-License-Identifier: MPL-2.0 */
/* Offline CPU-budget benchmark for the core runtime and optional effects. */
#include "mel.h"
#include "mel_effects.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct bench_options {
    uint32_t rate;
    uint32_t block;
    uint32_t voices;
    double seconds;
    double max_cpu_percent;
    int skip_effects;
} bench_options;

static void usage(FILE *out) {
    fprintf(out,
        "usage: mel_bench [options]\n"
        "  --rate HZ             sample rate (default 48000)\n"
        "  --block FRAMES        render block size, 1..2048 (default 64)\n"
        "  --seconds SECONDS     audio duration per case (default 2.0)\n"
        "  --voices COUNT        active voices (default min(32, MEL_MAX_VOICES))\n"
        "  --max-cpu-percent X   fail if either case exceeds X percent CPU\n"
        "  --skip-effects        run only the core benchmark\n"
        "  --help                show this help\n");
}

static int parse_u32(const char *text, uint32_t *out) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (errno != 0 || !end || *end != '\0' || value > UINT32_MAX) return 0;
    *out = (uint32_t)value;
    return 1;
}

static int parse_double(const char *text, double *out) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    double value = strtod(text, &end);
    if (errno != 0 || !end || *end != '\0' || !isfinite(value)) return 0;
    *out = value;
    return 1;
}

static void cleanup(mel_runtime *runtime, mel_effects *effects) {
    if (effects) mel_effects_destroy(effects);
    if (runtime) mel_runtime_destroy(runtime);
}

static int run_case(const char *label, const bench_options *opt,
                    uint32_t voices, int with_effects) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.sample_rate = opt->rate;
    cfg.max_voices = voices;
    cfg.master_gain = 0.75f;

    char err[128];
    mel_runtime *runtime = mel_runtime_create(&cfg, err, sizeof(err));
    if (!runtime) {
        fprintf(stderr, "mel_bench: create failed: %s\n", err);
        return 1;
    }

    mel_patch patch;
    mel_patch_init(&patch, 1, MEL_PATCH_MODAL);
    patch.base_freq = 220.0f;
    patch.duration_s = 30.0f;
    patch.gain = 0.03f;
    patch.brightness = 0.5f;
    patch.decay = 2.0f;
    patch.attack_s = 0.005f;
    patch.params.modal.partial_count = MEL_MAX_PARTIALS;
    patch.params.modal.stretch = 0.5f;
    if (mel_runtime_register_patch(runtime, &patch) != MEL_OK) {
        fprintf(stderr, "mel_bench: patch registration failed\n");
        cleanup(runtime, NULL);
        return 1;
    }

    for (uint32_t i = 0; i < voices; ++i) {
        mel_event event;
        mel_event_init_play(&event, 1, 1.0f,
                            0.5f + 0.02f * (float)(i % 16u), 0,
                            i % MEL_BUS_COUNT, 0, i + 1u, 0);
        if (mel_runtime_post_event(runtime, &event) != MEL_OK) {
            fprintf(stderr, "mel_bench: event post failed\n");
            cleanup(runtime, NULL);
            return 1;
        }
    }

    mel_effects *effects = NULL;
    if (with_effects) {
        effects = mel_effects_create(opt->rate, err, sizeof(err));
        if (!effects) {
            fprintf(stderr, "mel_bench: effects create failed: %s\n", err);
            cleanup(runtime, NULL);
            return 1;
        }
        mel_effects_config fx;
        mel_effects_config_default(&fx);
        fx.delay_time_s = 0.12f;
        fx.delay_feedback = 0.30f;
        fx.delay_mix = 0.25f;
        fx.chorus_depth_s = 0.005f;
        fx.chorus_mix = 0.25f;
        fx.drive = 1.5f;
        fx.compressor_threshold = 0.25f;
        fx.compressor_ratio = 3.0f;
        fx.duck_depth = 0.5f;
        fx.duck_release_s = 0.20f;
        if (mel_effects_configure(effects, &fx) != MEL_OK ||
            mel_effects_attach(effects, runtime) != MEL_OK) {
            fprintf(stderr, "mel_bench: effects setup failed\n");
            cleanup(runtime, effects);
            return 1;
        }
        mel_effects_duck(effects, 0.5f, 0.2f);
    }

    float block[2048 * 2];
    if (mel_runtime_render(runtime, block, opt->block, 0, 0) != MEL_OK) {
        fprintf(stderr, "mel_bench: warmup render failed\n");
        cleanup(runtime, effects);
        return 1;
    }

    const uint64_t total_frames =
        (uint64_t)(opt->seconds * (double)opt->rate + 0.5);
    uint64_t frame_index = 0;
    uint32_t last_frames = 0;
    int render_ok = 1;
    clock_t start = clock();
    while (frame_index < total_frames) {
        uint64_t remaining = total_frames - frame_index;
        uint32_t frames = remaining < (uint64_t)opt->block
            ? (uint32_t)remaining : opt->block;
        uint64_t anchor_ns = (uint64_t)((long double)frame_index *
                                        1000000000.0L /
                                        (long double)opt->rate);
        int result = mel_runtime_render(runtime, block, frames, frame_index,
                                        anchor_ns);
        if (result != MEL_OK) {
            render_ok = 0;
            break;
        }
        last_frames = frames;
        frame_index += frames;
    }
    clock_t end = clock();

    int output_ok = render_ok;
    for (uint32_t i = 0; output_ok && i < last_frames * 2u; ++i) {
        if (!isfinite(block[i]) || block[i] < -1.0f || block[i] > 1.0f)
            output_ok = 0;
    }

    mel_runtime_stats stats;
    mel_runtime_get_stats(runtime, &stats);
    const double audio_s = (double)total_frames / (double)opt->rate;
    double cpu_s = (double)(end - start) / (double)CLOCKS_PER_SEC;
    if (cpu_s <= 1.0e-9) cpu_s = 1.0e-9;
    const double cpu_percent = cpu_s / audio_s * 100.0;
    const double realtime_x = audio_s / cpu_s;

    printf("mel_bench %-7s rate=%u block=%u voices=%u frames=%llu "
           "cpu_ms=%.3f audio_s=%.3f cpu_percent=%.3f realtime_x=%.1f "
           "active=%u\n",
           label, opt->rate, opt->block, voices,
           (unsigned long long)total_frames, cpu_s * 1000.0, audio_s,
           cpu_percent, realtime_x, stats.active_voices);
    fflush(stdout);

    int exit_code = 0;
    if (!output_ok) {
        fprintf(stderr, "mel_bench: %s render or output validation failed\n",
                label);
        exit_code = 1;
    } else if (opt->max_cpu_percent > 0.0 &&
               cpu_percent > opt->max_cpu_percent) {
        fprintf(stderr,
                "mel_bench: %s exceeded CPU budget %.3f%% > %.3f%%\n",
                label, cpu_percent, opt->max_cpu_percent);
        exit_code = 1;
    }
    cleanup(runtime, effects);
    return exit_code;
}

int main(int argc, char **argv) {
    bench_options opt;
    memset(&opt, 0, sizeof(opt));
    opt.rate = MEL_DEFAULT_SAMPLE_RATE;
    opt.block = MEL_DEFAULT_BLOCK_FRAMES;
    opt.voices = 0;
    opt.seconds = 2.0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(argv[i], "--skip-effects") == 0) {
            opt.skip_effects = 1;
        } else if (strcmp(argv[i], "--rate") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &opt.rate)) {
                fprintf(stderr, "mel_bench: invalid --rate\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--block") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &opt.block)) {
                fprintf(stderr, "mel_bench: invalid --block\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            if (!parse_double(argv[++i], &opt.seconds)) {
                fprintf(stderr, "mel_bench: invalid --seconds\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--voices") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &opt.voices)) {
                fprintf(stderr, "mel_bench: invalid --voices\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--max-cpu-percent") == 0 &&
                   i + 1 < argc) {
            if (!parse_double(argv[++i], &opt.max_cpu_percent)) {
                fprintf(stderr, "mel_bench: invalid --max-cpu-percent\n");
                return 2;
            }
        } else {
            usage(stderr);
            return 2;
        }
    }

    mel_limits limits;
    mel_get_limits(&limits);
    if (opt.rate < limits.sample_rate_min ||
        opt.rate > limits.sample_rate_max) {
        fprintf(stderr, "mel_bench: rate outside %u..%u\n",
                limits.sample_rate_min, limits.sample_rate_max);
        return 2;
    }
    if (opt.block == 0u || opt.block > 2048u) {
        fprintf(stderr, "mel_bench: block must be in 1..2048\n");
        return 2;
    }
    if (opt.seconds < 0.01 || opt.seconds > 3600.0) {
        fprintf(stderr, "mel_bench: seconds must be in 0.01..3600\n");
        return 2;
    }
    if (opt.max_cpu_percent < 0.0 || opt.max_cpu_percent > 10000.0) {
        fprintf(stderr, "mel_bench: invalid --max-cpu-percent\n");
        return 2;
    }
    uint32_t voices = opt.voices;
    if (voices == 0u) {
        voices = limits.max_voices < MEL_DEFAULT_MAX_VOICES
            ? limits.max_voices : MEL_DEFAULT_MAX_VOICES;
    }
    if (voices > limits.max_voices) {
        fprintf(stderr, "mel_bench: voices exceeds MEL_MAX_VOICES=%u\n",
                limits.max_voices);
        return 2;
    }

    int failed = run_case("core", &opt, voices, 0);
    if (!opt.skip_effects)
        failed |= run_case("effects", &opt, voices, 1);
    return failed ? 1 : 0;
}
