/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Optional Echeia transport adapter for Melos.
 *
 * Echeia owns the device/backend, render clock, event intake, block chunking,
 * and final output guard. This adapter owns one Melos runtime and implements
 * Echeia's replaceable renderer ABI. The adapter state is caller-owned and
 * must remain at a stable address until the Echeia engine is destroyed.
 *
 * Melos events are submitted as Echeia user events of type
 * MELOS_ECHEIA_EVENT (>= ECH_RENDER_EVENT_USER_MIN) with a melos_event payload.
 * The adapter advertises no legacy PCM-source capability, so legacy Echeia
 * play/stop/update calls are rejected by the engine instead of entering the
 * Melos renderer.
 */
#ifndef MELOS_ECHEIA_H
#define MELOS_ECHEIA_H

#include "echeia.h"
#include "melos.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MELOS_ECHEIA_EVENT (ECH_RENDER_EVENT_USER_MIN + 0u)

typedef struct melos_echeia_adapter melos_echeia_adapter;

/* Called once from renderer.init on the engine owner thread before device
 * activation. Register patches/samples, configure the score and effects here.
 * Return 0 on success, non-zero to abort engine creation. */
typedef int (*melos_echeia_configure_fn)(void *user, melos_runtime *runtime);

typedef struct melos_echeia_config {
    const char *name;                  /* NULL => "melos"; must outlive engine */
    uint32_t max_block_frames;         /* 0 => unlimited; advertised to Echeia */
    uint32_t preferred_block_frames;   /* advisory */
    melos_runtime_config runtime;
    melos_echeia_configure_fn configure;
    void *user;
} melos_echeia_config;

struct melos_echeia_adapter {
    melos_runtime *runtime;            /* non-NULL while the engine is active */
    melos_echeia_config config;
    int initialized;
    int failed;
    int shutdown_done;
    char error[192];
};

void melos_echeia_config_default(melos_echeia_config *config);

/* Returns a renderer descriptor by value. Pass &descriptor to
 * ech_create_with_renderer(). `adapter` must stay at a stable address. */
ech_renderer melos_echeia_renderer(melos_echeia_adapter *adapter);

/* Active runtime for controls/events while the engine is alive, else NULL.
 * Safe to call from the producer thread after engine creation succeeds. */
melos_runtime *melos_echeia_runtime(melos_echeia_adapter *adapter);

/* Post a Melos event through Echeia's bounded user-event queue. Uses
 * event->timestamp_ns (0 = immediate). Returns an ECH_* status. */
int melos_echeia_send(struct ech *engine, const melos_event *event);

/* The adapter's latched error text, or NULL while healthy. Valid until the
 * adapter is destroyed. */
const char *melos_echeia_error(const melos_echeia_adapter *adapter);

#ifdef __cplusplus
}
#endif

#endif
