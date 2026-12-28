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
 * MEL_ECHEIA_EVENT (>= ECH_RENDER_EVENT_USER_MIN) with a mel_event payload.
 * The adapter advertises no legacy PCM-source capability, so legacy Echeia
 * play/stop/update calls are rejected by the engine instead of entering the
 * Melos renderer.
 */
#ifndef MEL_ECHEIA_H
#define MEL_ECHEIA_H

#include "echeia_all.h"
#include "mel.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MEL_ECHEIA_BUILDING_SHARED)
#    define MEL_ECHEIA_API __declspec(dllexport)
#  elif defined(MEL_USING_SHARED)
#    define MEL_ECHEIA_API __declspec(dllimport)
#  else
#    define MEL_ECHEIA_API
#  endif
#elif defined(MEL_ECHEIA_BUILDING_SHARED) && (defined(__GNUC__) || defined(__clang__))
#  define MEL_ECHEIA_API __attribute__((visibility("default")))
#else
#  define MEL_ECHEIA_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MEL_ECHEIA_EVENT (ECH_RENDER_EVENT_USER_MIN + 0u)

typedef struct mel_echeia_adapter mel_echeia_adapter;

/* Called once from renderer.init on the engine owner thread before device
 * activation. Register patches/samples, configure the score and effects here.
 * Return 0 on success, non-zero to abort engine creation. If teardown is set,
 * it is called before the runtime is destroyed after a configure failure. */
typedef int (*mel_echeia_configure_fn)(void *user, mel_runtime *runtime);

/* Called before the adapter destroys its runtime on engine shutdown or after
 * configure failure. Detach effects and release any resources tied to the
 * runtime here; the runtime is invalid as soon as this callback returns. */
typedef void (*mel_echeia_teardown_fn)(void *user, mel_runtime *runtime);

typedef struct mel_echeia_config {
    const char *name;                  /* NULL => "mel"; must outlive engine */
    uint32_t max_block_frames;         /* 0 => unlimited; advertised to Echeia */
    uint32_t preferred_block_frames;   /* advisory */
    /* runtime.sample_rate == 0 adopts the engine's renderer sample rate; a
     * non-zero value must match it. Master gain is controlled through
     * MEL_CONTROL_MASTER_GAIN. */
    mel_runtime_config runtime;
    mel_echeia_configure_fn configure;
    mel_echeia_teardown_fn teardown;
    void *user;
} mel_echeia_config;

struct mel_echeia_adapter {
    _Atomic(mel_runtime *) runtime;  /* non-NULL while the engine is active */
    mel_echeia_config config;
    int initialized;
    _Atomic int failed;              /* 0 healthy, 1 publishing, 2 latched */
    int shutdown_done;
    char error[192];                 /* immutable once failed reaches 2 */
};

/* Fill config with defaults: name="mel", max_block_frames=256,
 * preferred_block_frames=64, runtime defaults with sample_rate=0 (adopt
 * Echeia's renderer rate), no configure/teardown callbacks. NULL ignored. */
MEL_ECHEIA_API void mel_echeia_config_default(mel_echeia_config *config);

/* Returns a renderer descriptor by value. Pass &descriptor to
 * ech_create_with_renderer(). `adapter` must stay at a stable address until
 * the engine is destroyed. The adapter adopts the engine sample rate when
 * config.runtime.sample_rate==0 and rejects a mismatch otherwise. Destroying
 * the engine requires producer-side quiescence: stop calling the runtime and
 * adapter accessors before Echeia shutdown begins. */
MEL_ECHEIA_API ech_renderer mel_echeia_renderer(mel_echeia_adapter *adapter);

/* Active runtime for controls and state queries while the engine is alive,
 * else NULL. Safe to call from the producer thread after engine creation
 * succeeds, provided the engine is not being destroyed. While the adapter is
 * active, do NOT call mel_runtime_post_event() or mel_runtime_play() directly;
 * the adapter owns the runtime's event producer and all events must go through
 * mel_echeia_send(). */
MEL_ECHEIA_API mel_runtime *mel_echeia_runtime(mel_echeia_adapter *adapter);

/* Post a Melos event through Echeia's bounded user-event queue. This is the
 * only supported event path while the adapter is active. Uses
 * event->timestamp_ns (0 = immediate). Returns ECH_ERR_INVALID for NULL
 * arguments or another ECH_* status from Echeia. */
MEL_ECHEIA_API int mel_echeia_send(struct ech *engine, const mel_event *event);

/* The adapter's latched error text, or NULL while healthy. Valid until the
 * adapter is destroyed. */
MEL_ECHEIA_API const char *mel_echeia_error(const mel_echeia_adapter *adapter);

#ifdef __cplusplus
}
#endif

#endif
