// SPDX-License-Identifier: MPL-2.0
const std = @import("std");
const score = @import("melos_score");

test "score binding exposes defaults" {
    _ = score.defaultConfig();
    _ = score.emptyStep();
    try std.testing.expect(score.max_steps > 0);
    try std.testing.expect(score.max_tracks > 0);
}
