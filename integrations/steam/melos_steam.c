/* SPDX-License-Identifier: MPL-2.0 */
#include "melos_steam.h"

#include <string.h>

#if defined(MELOS_ENABLE_STEAM_AUDIO)
#if defined(__has_include)
#if __has_include(<phonon.h>)
#include <phonon.h>
#define MELOS_STEAM_SDK_HEADERS 1
#endif
#endif
#ifndef MELOS_STEAM_SDK_HEADERS
#error "MELOS_ENABLE_STEAM_AUDIO requires Steam Audio phonon.h on the include path"
#endif
#endif

struct melos_steam_context {
    melos_steam_config config;
    uint32_t api_marker;
};

void melos_steam_config_default(melos_steam_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->sample_rate = 48000u;
    config->max_sources = 32u;
    config->master_gain = 1.0f;
}

int melos_steam_available(void) {
    /* The API contract and lifecycle boundary are implemented, but the
     * Steam Audio SDK renderer (HRTF, reflections, occlusion, real device
     * validation) is not present in this build. Report that honestly. */
    return 0;
}

static void write_error(char *err, size_t err_cap, const char *text) {
    if (!err || err_cap == 0 || !text) return;
    size_t i = 0;
    while (i + 1 < err_cap && text[i]) {
        err[i] = text[i];
        ++i;
    }
    err[i] = '\0';
}

melos_steam_context *melos_steam_create(const melos_steam_config *config,
                                        char *err, size_t err_cap) {
    if (!config) {
        write_error(err, err_cap, "invalid Steam Audio config");
        return NULL;
    }
    if (config->sample_rate < MELOS_SAMPLE_RATE_MIN ||
        config->sample_rate > MELOS_SAMPLE_RATE_MAX ||
        config->max_sources == 0 ||
        config->max_sources > MELOS_MAX_VOICES) {
        write_error(err, err_cap, "invalid Steam Audio sample rate or sources");
        return NULL;
    }
#ifdef MELOS_STEAM_SDK_HEADERS
    write_error(err, err_cap,
                "Steam Audio SDK headers found, but the phonon renderer "
                "adapter is not implemented in this build");
#else
    write_error(err, err_cap,
                "built without Steam Audio SDK; optional acoustic module "
                "unavailable");
#endif
    return NULL;
}

void melos_steam_destroy(melos_steam_context *context) {
    (void)context;
}

int melos_steam_process(melos_steam_context *context,
                        const melos_steam_block *in, float *out_stereo) {
    (void)context;
    (void)in;
    (void)out_stereo;
    return MELOS_ERR_UNSUPPORTED;
}
