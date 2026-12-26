/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Optional Steam Audio acoustic post-module contract.
 *
 * Melos splits rendering into two caller-owned buffers:
 *   - stereo_2d: interleaved stereo for music, UI, and non-spatial sources.
 *   - dry_mono:  planar dry mono for SPATIAL voices only (melos_source_block
 *                describes each slot).
 *
 * This module, when backed by Steam Audio, owns HRTF, attenuation,
 * reflections, and occlusion for dry_mono, then mixes the resulting stereo
 * with stereo_2d exactly once. The core never includes Steam Audio headers and
 * never applies a second pan/spatializer to these buffers.
 *
 * This checkout does not contain the Steam Audio SDK. The contract types and
 * compile-time option exist, and melos_steam_available() honestly reports 0;
 * create() returns NULL with MELOS_ERR_UNSUPPORTED semantics. Real SDK-backed
 * processing and hardware validation remain pending.
 */
#ifndef MELOS_STEAM_H
#define MELOS_STEAM_H

#include "melos.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MELOS_ACOUSTIC_MATERIAL_ID_NONE 0u
#define MELOS_ACOUSTIC_SCENE_FLAG_PROXY_VALID (1u << 0)
/* Current Polychroma levels are open ground only: this flag marks geometry
 * that is explicitly insufficient for occlusion/reflection/portals. */
#define MELOS_ACOUSTIC_SCENE_FLAG_OPEN_GROUND_ONLY (1u << 1)

/* Stable material IDs are explicit values referenced by triangles, not array
 * indices. Materials are immutable for the lifetime of a scene snapshot. */
typedef struct melos_acoustic_material {
    uint32_t id;          /* non-zero, stable across level edits */
    float absorption;     /* [0,1] broadband proxy */
    float scattering;     /* [0,1] */
    float transmission;   /* [0,1] */
} melos_acoustic_material;

/* Flat triangle proxy geometry in world space (OpenGL RH, +Y up, -Z forward).
 * Material IDs missing from the snapshot resolve to conservative defaults. */
typedef struct melos_acoustic_triangle {
    float v0[3];
    float v1[3];
    float v2[3];
    uint32_t material_id;
} melos_acoustic_triangle;

/* Published as an immutable snapshot by the producer thread. The owner keeps
 * all pointed arrays alive until a newer snapshot (or destruction) and must
 * not mutate a snapshot while it can be read by process(). */
typedef struct melos_acoustic_scene_snapshot {
    uint64_t epoch;
    const melos_acoustic_triangle *triangles;
    uint32_t triangle_count;
    const melos_acoustic_material *materials;
    uint32_t material_count;
    uint32_t flags;
} melos_acoustic_scene_snapshot;

typedef struct melos_steam_config {
    uint32_t sample_rate;
    uint32_t max_sources;  /* 1..MELOS_MAX_VOICES */
    float master_gain;
} melos_steam_config;

typedef struct melos_steam_block {
    const float *stereo_2d;            /* interleaved stereo, frames * 2 */
    const float *dry_mono;             /* max_sources * frames, planar */
    const melos_source_block *sources; /* max_sources entries */
    uint32_t source_count;             /* <= max_sources */
    uint32_t max_sources;
    uint32_t frames;
    uint64_t frame_index;
    const melos_acoustic_scene_snapshot *scene;
    float listener_position[3];
    float listener_forward[3];
    float listener_up[3];
} melos_steam_block;

typedef struct melos_steam_context melos_steam_context;

void melos_steam_config_default(melos_steam_config *config);
int melos_steam_available(void);

/* Owner thread only. Returns NULL when the SDK backend is unavailable; err
 * receives a NUL-terminated reason when provided. */
melos_steam_context *melos_steam_create(const melos_steam_config *config,
                                        char *err, size_t err_cap);
void melos_steam_destroy(melos_steam_context *context);

/* Render thread. No allocation, locks, I/O, or logging. Produces interleaved
 * stereo output from dry spatial sources plus the 2D bus. Returns MELOS_OK or
 * a negative melos_result. */
int melos_steam_process(melos_steam_context *context,
                        const melos_steam_block *in, float *out_stereo);

#ifdef __cplusplus
}
#endif

#endif
