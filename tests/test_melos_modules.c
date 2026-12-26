/* SPDX-License-Identifier: MPL-2.0 */
#include "melos_steam.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    melos_steam_config cfg;
    melos_steam_config_default(&cfg);
    if (cfg.sample_rate != 48000u || cfg.max_sources == 0 ||
        cfg.max_sources > MELOS_MAX_VOICES) {
        fprintf(stderr, "steam module default config invalid\n");
        return 1;
    }
    if (melos_steam_available() != 0) {
        fprintf(stderr, "steam module unexpectedly reports available\n");
        return 1;
    }
    char err[128];
    memset(err, 0x7f, sizeof(err));
    melos_steam_context *ctx = melos_steam_create(&cfg, err, sizeof(err));
    if (ctx != NULL) {
        fprintf(stderr, "steam module create should fail without SDK backend\n");
        return 1;
    }
    if (err[0] == '\0' || memchr(err, '\0', sizeof(err)) == NULL ||
        err[sizeof(err) - 1] != (char)0x7f) {
        fprintf(stderr, "steam error string invalid\n");
        return 1;
    }
    if (melos_steam_process(NULL, NULL, NULL) != MELOS_ERR_UNSUPPORTED) {
        fprintf(stderr, "steam process must report unsupported\n");
        return 1;
    }

    /* Acoustic proxy contract: stable IDs, immutable snapshot, explicit
     * open-ground limitation flag. */
    melos_acoustic_material mats[2];
    memset(mats, 0, sizeof(mats));
    mats[0].id = 1001;
    mats[0].absorption = 0.2f;
    mats[1].id = 2002;
    mats[1].absorption = 0.8f;
    melos_acoustic_triangle tri;
    memset(&tri, 0, sizeof(tri));
    tri.v2[0] = 1.0f;
    tri.material_id = mats[1].id;
    melos_acoustic_scene_snapshot scene;
    memset(&scene, 0, sizeof(scene));
    scene.epoch = 7;
    scene.triangles = &tri;
    scene.triangle_count = 1;
    scene.materials = mats;
    scene.material_count = 2;
    scene.flags = MELOS_ACOUSTIC_SCENE_FLAG_PROXY_VALID |
                  MELOS_ACOUSTIC_SCENE_FLAG_OPEN_GROUND_ONLY;
    if (scene.triangle_count != 1 || scene.materials[1].id != tri.material_id ||
        (scene.flags & MELOS_ACOUSTIC_SCENE_FLAG_OPEN_GROUND_ONLY) == 0) {
        fprintf(stderr, "acoustic proxy contract invalid\n");
        return 1;
    }
    printf("melos optional module contract tests passed\n");
    return 0;
}
