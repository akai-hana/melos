/* SPDX-License-Identifier: MPL-2.0 */
#include "test_mel_common.h"
#include "test_helpers.h"

#include <stdio.h>

int main(void) {
    if (test_config_errors_limits()) return 1;
    if (test_patch_validation()) return 1;
    if (test_event_validation()) return 1;
    if (test_master_gain_and_controls()) return 1;
    if (test_voices_stealing_diagnostics()) return 1;
    if (test_timing_events()) return 1;
    if (test_generators_samples_and_split()) return 1;
    if (test_post_process_and_rates()) return 1;
    if (test_patch_seed_and_split_steal()) return 1;
    if (test_determinism_partition()) return 1;
    printf("test_mel: ok\n");
    return 0;
}
