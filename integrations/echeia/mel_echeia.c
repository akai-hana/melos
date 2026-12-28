/* SPDX-License-Identifier: MPL-2.0 */
#include "mel_echeia.h"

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

static int set_error(mel_echeia_adapter *adapter, const char *text) {
    if (!adapter || !text) return 0;
    /* State machine: 0 = healthy, 1 = publishing error text, 2 = latched.
     * The CAS guarantees one writer owns adapter->error until it is fully
     * copied and published with the release store to state 2. */
    int expected = 0;
    if (!atomic_compare_exchange_strong_explicit(
            &adapter->failed, &expected, 1, memory_order_acq_rel,
            memory_order_acquire)) {
        return 0;
    }
    copy_string(adapter->error, sizeof(adapter->error), text);
    atomic_store_explicit(&adapter->failed, 2, memory_order_release);
    return 1;
}

static void report_init_error(mel_echeia_adapter *adapter, char *err,
                              size_t err_cap, const char *text) {
    const int published = set_error(adapter, text);
    if (err && err_cap) {
        const int state = atomic_load_explicit(&adapter->failed,
                                               memory_order_acquire);
        copy_string(err, err_cap,
                    published || state == 2 ? adapter->error : text);
    }
}

void mel_echeia_config_default(mel_echeia_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->name = "mel";
    config->max_block_frames = 256u;
    config->preferred_block_frames = 64u;
    mel_runtime_config_default(&config->runtime);
    config->runtime.sample_rate = 0u;
}

static int adapter_init(void **state, const ech_renderer_init *cfg,
                        ech_renderer_info *info, char *err,
                        size_t err_cap) {
    mel_echeia_adapter *adapter =
        (state && *state) ? (mel_echeia_adapter *)*state : NULL;
    if (!adapter || !cfg || !info) return -1;
    atomic_store_explicit(&adapter->runtime, NULL, memory_order_release);
    adapter->initialized = 0;
    adapter->shutdown_done = 0;
    adapter->error[0] = '\0';
    atomic_store_explicit(&adapter->failed, 0, memory_order_release);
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
    if (cfg->sample_rate < MEL_SAMPLE_RATE_MIN ||
        cfg->sample_rate > MEL_SAMPLE_RATE_MAX) {
        report_init_error(adapter, err, err_cap,
                          "sample rate outside Melos supported range");
        return -1;
    }

    mel_runtime_config runtime_config = adapter->config.runtime;
    if (runtime_config.sample_rate == 0u) {
        runtime_config.sample_rate = cfg->sample_rate;
    } else if (runtime_config.sample_rate != cfg->sample_rate) {
        report_init_error(adapter, err, err_cap,
                          "Melos runtime sample rate must match Echeia");
        return -1;
    }

    char create_err[128];
    create_err[0] = '\0';
    mel_runtime *runtime = mel_runtime_create(&runtime_config, create_err,
                                              sizeof(create_err));
    if (!runtime) {
        report_init_error(adapter, err, err_cap,
                          create_err[0] ? create_err
                                        : "failed to create Melos runtime");
        return -1;
    }
    if (adapter->config.configure) {
        if (adapter->config.configure(adapter->config.user, runtime) != 0) {
            if (adapter->config.teardown)
                adapter->config.teardown(adapter->config.user, runtime);
            mel_runtime_destroy(runtime);
            report_init_error(adapter, err, err_cap,
                              "Melos configuration callback failed");
            return -1;
        }
    }
    info->max_block_frames = adapter->config.max_block_frames;
    info->preferred_block_frames = adapter->config.preferred_block_frames;
    info->format = ECH_RENDER_FORMAT_F32_INTERLEAVED;
    info->channels = 2u;
    info->caps = 0u;
    atomic_store_explicit(&adapter->runtime, runtime, memory_order_release);
    adapter->initialized = 1;
    return 0;
}

static void adapter_fail(mel_echeia_adapter *adapter, const char *text) {
    if (!adapter) return;
    set_error(adapter, text);
}

static int adapter_process(void *state, const ech_render_block *block) {
    mel_echeia_adapter *adapter = (mel_echeia_adapter *)state;
    if (!adapter) return -1;
    if (atomic_load_explicit(&adapter->failed, memory_order_acquire)) return -1;
    mel_runtime *runtime = atomic_load_explicit(&adapter->runtime,
                                                memory_order_acquire);
    if (!runtime) return -1;
    if (!block || (block->frames > 0 && !block->out) ||
        (block->event_count > 0 && !block->events)) {
        adapter_fail(adapter, "invalid Echeia render block");
        return -1;
    }

    for (uint32_t i = 0; i < block->event_count; ++i) {
        const ech_render_event *incoming = &block->events[i];
        if (incoming->type != MEL_ECHEIA_EVENT) continue;
        if (incoming->payload_size != sizeof(mel_event)) continue;
        mel_event event;
        memcpy(&event, &incoming->payload.bytes[0], sizeof(event));
        if (event.timestamp_ns == 0) event.timestamp_ns = incoming->timestamp_ns;
        /* Ring-full is a bounded drop handled inside Melos; malformed events
         * are ignored rather than faulting the audio thread. */
        (void)mel_runtime_post_event(runtime, &event);
    }

    /* Echeia's legacy block->master_gain is intentionally ignored so master
     * gain has one authoritative path: MEL_CONTROL_MASTER_GAIN. */
    int rc = mel_runtime_render(runtime, block->frames > 0 ? block->out : NULL,
                                block->frames, block->frame_index,
                                block->anchor_ns);
    if (rc != MEL_OK) {
        adapter_fail(adapter, "Melos render failed");
        return -1;
    }
    return 0;
}

static void adapter_shutdown(void *state) {
    mel_echeia_adapter *adapter = (mel_echeia_adapter *)state;
    if (!adapter || adapter->shutdown_done) return;
    mel_runtime *runtime = atomic_load_explicit(&adapter->runtime,
                                                memory_order_acquire);
    if (runtime) {
        if (adapter->config.teardown)
            adapter->config.teardown(adapter->config.user, runtime);
        mel_runtime_destroy(runtime);
        atomic_store_explicit(&adapter->runtime, NULL, memory_order_release);
    }
    adapter->initialized = 0;
    adapter->shutdown_done = 1;
}

ech_renderer mel_echeia_renderer(mel_echeia_adapter *adapter) {
    ech_renderer renderer;
    memset(&renderer, 0, sizeof(renderer));
    renderer.abi_version = ECH_RENDERER_ABI_VERSION;
    renderer.name = (adapter && adapter->config.name) ? adapter->config.name
                                                       : "mel";
    renderer.state = adapter;
    renderer.init = adapter_init;
    renderer.process = adapter_process;
    renderer.shutdown = adapter_shutdown;
    return renderer;
}

mel_runtime *mel_echeia_runtime(mel_echeia_adapter *adapter) {
    if (!adapter) return NULL;
    if (atomic_load_explicit(&adapter->failed, memory_order_acquire))
        return NULL;
    return atomic_load_explicit(&adapter->runtime, memory_order_acquire);
}

int mel_echeia_send(struct ech *engine, const mel_event *event) {
    if (!engine || !event) return ECH_ERR_INVALID;
    return ech_post_render_event(engine, MEL_ECHEIA_EVENT, event,
                                 (uint32_t)sizeof(*event), event->timestamp_ns);
}

const char *mel_echeia_error(const mel_echeia_adapter *adapter) {
    if (!adapter) return NULL;
    if (atomic_load_explicit(&adapter->failed, memory_order_acquire) != 2)
        return NULL;
    return adapter->error;
}
