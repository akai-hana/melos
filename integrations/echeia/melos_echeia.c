/* SPDX-License-Identifier: MPL-2.0 */
#include "melos_echeia.h"

#include <string.h>

static void copy_string(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    while (i + 1 < cap && src && src[i]) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static void set_error(melos_echeia_adapter *adapter, const char *text) {
    if (!adapter || !text) return;
    copy_string(adapter->error, sizeof(adapter->error), text);
    adapter->failed = 1;
}

static void report_init_error(melos_echeia_adapter *adapter, char *err,
                              size_t err_cap, const char *text) {
    set_error(adapter, text);
    if (err && err_cap) copy_string(err, err_cap, adapter->error);
}

void melos_echeia_config_default(melos_echeia_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->name = "melos";
    config->max_block_frames = 256u;
    config->preferred_block_frames = 64u;
    melos_runtime_config_default(&config->runtime);
}

static int adapter_init(void *state, const ech_renderer_init *cfg,
                        ech_renderer_info *info, char *err,
                        size_t err_cap) {
    melos_echeia_adapter *adapter = (melos_echeia_adapter *)state;
    if (!adapter || !cfg || !info) return -1;
    adapter->runtime = NULL;
    adapter->initialized = 0;
    adapter->shutdown_done = 0;
    adapter->error[0] = '\0';
    if (adapter->config.runtime.sample_rate == 0)
        adapter->config.runtime.sample_rate = cfg->sample_rate;
    if (cfg->abi_version != ECH_RENDERER_ABI_VERSION) {
        report_init_error(adapter, err, err_cap,
                          "unsupported Echeia renderer ABI");
        return -1;
    }
    if (cfg->channels != 2u ||
        cfg->format != ECH_RENDER_FORMAT_F32_INTERLEAVED) {
        report_init_error(adapter, err, err_cap,
                          "Melos requires stereo float32 interleaved output");
        return -1;
    }
    if (cfg->sample_rate < MELOS_SAMPLE_RATE_MIN ||
        cfg->sample_rate > MELOS_SAMPLE_RATE_MAX) {
        report_init_error(adapter, err, err_cap,
                          "sample rate outside Melos supported range");
        return -1;
    }

    char create_err[128];
    create_err[0] = '\0';
    melos_runtime *runtime = melos_runtime_create(
        &adapter->config.runtime, cfg->sample_rate, create_err,
        sizeof(create_err));
    if (!runtime) {
        report_init_error(adapter, err, err_cap,
                          create_err[0] ? create_err
                                        : "failed to create Melos runtime");
        return -1;
    }
    adapter->runtime = runtime;
    if (adapter->config.configure) {
        if (adapter->config.configure(adapter->config.user, runtime) != 0) {
            melos_runtime_destroy(runtime);
            adapter->runtime = NULL;
            report_init_error(adapter, err, err_cap,
                              "Melos configuration callback failed");
            return -1;
        }
    }
    info->max_block_frames = adapter->config.max_block_frames;
    info->preferred_block_frames = adapter->config.preferred_block_frames;
    info->caps = 0u;
    adapter->initialized = 1;
    adapter->failed = 0;
    adapter->error[0] = '\0';
    return 0;
}

static void adapter_fail(melos_echeia_adapter *adapter, const char *text) {
    if (!adapter) return;
    adapter->failed = 1;
    copy_string(adapter->error, sizeof(adapter->error), text);
}

static int adapter_process(void *state, const ech_render_block *block) {
    melos_echeia_adapter *adapter = (melos_echeia_adapter *)state;
    if (!adapter || !adapter->runtime) return -1;
    if (adapter->failed) return -1;
    if (!block || (block->frames > 0 && !block->out)) {
        adapter_fail(adapter, "invalid Echeia render block");
        return -1;
    }

    for (uint32_t i = 0; i < block->event_count; ++i) {
        const ech_render_event *incoming = &block->events[i];
        if (incoming->type != MELOS_ECHEIA_EVENT) continue;
        if (incoming->payload_size != sizeof(melos_event)) continue;
        melos_event event;
        memcpy(&event, &incoming->payload.bytes[0], sizeof(event));
        if (event.timestamp_ns == 0) event.timestamp_ns = incoming->timestamp_ns;
        /* Ring-full is a bounded drop handled inside Melos; malformed events
         * are ignored rather than faulting the audio thread. */
        (void)melos_runtime_post_event(adapter->runtime, &event);
    }

    int rc = melos_runtime_render(
        adapter->runtime, block->frames > 0 ? block->out : NULL,
        block->frames, block->frame_index, block->anchor_ns,
        block->master_gain);
    if (rc != MELOS_OK) {
        adapter_fail(adapter, "Melos render failed");
        return -1;
    }
    return 0;
}

static void adapter_shutdown(void *state) {
    melos_echeia_adapter *adapter = (melos_echeia_adapter *)state;
    if (!adapter || adapter->shutdown_done) return;
    if (adapter->runtime) {
        melos_runtime_destroy(adapter->runtime);
        adapter->runtime = NULL;
    }
    adapter->initialized = 0;
    adapter->shutdown_done = 1;
}

ech_renderer melos_echeia_renderer(melos_echeia_adapter *adapter) {
    ech_renderer renderer;
    memset(&renderer, 0, sizeof(renderer));
    renderer.abi_version = ECH_RENDERER_ABI_VERSION;
    renderer.name = (adapter && adapter->config.name) ? adapter->config.name
                                                       : "melos";
    renderer.state = adapter;
    renderer.init = adapter_init;
    renderer.process = adapter_process;
    renderer.shutdown = adapter_shutdown;
    return renderer;
}

melos_runtime *melos_echeia_runtime(melos_echeia_adapter *adapter) {
    if (!adapter || adapter->failed) return NULL;
    return adapter->runtime;
}

int melos_echeia_send(struct ech *engine, const melos_event *event) {
    if (!engine || !event) return ECH_ERR_INVALID;
    return ech_post_render_event(engine, MELOS_ECHEIA_EVENT, event,
                                 (uint32_t)sizeof(*event), event->timestamp_ns);
}

const char *melos_echeia_error(const melos_echeia_adapter *adapter) {
    if (!adapter || !adapter->failed) return NULL;
    return adapter->error;
}
