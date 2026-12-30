# SPDX-License-Identifier: Apache-2.0
"""Analytical checks for the Deck search. Run python -B layer/tests/test_search.py.

These check coordinates, sample weights and host/shader contracts. They do not
model driver rounding of texture taps, measure performance or replace Vulkan tests.
"""

import random
import re
import struct
import unittest
from pathlib import Path


PATCH = (Path(__file__).parents[1] / "patches/zerofg-deck-search.patch").read_text(encoding="utf-8")
ADDED = "\n".join(line[1:] for line in PATCH.splitlines() if line.startswith("+") and not line.startswith("+++"))
SIDE = int(re.search(r"shared uint fineTile\[(\d+) \*", ADDED)[1])
TILE = int(re.search(r"origin = ivec2\(gl_WorkGroupID.xy\) \* (\d+);", ADDED)[1])


def half(value):
    return struct.unpack("<e", struct.pack("<e", value))[0]


def reference(fine, x, y):
    """Four bilinear taps at (+/-0.5, +/-0.5) around the even sample."""
    rows = len(fine)
    cols = len(fine[0])
    xs = [max(0, min(cols - 1, 2 * x + i)) for i in (-1, 0, 0, 1)]
    ys = [max(0, min(rows - 1, 2 * y + j)) for j in (-1, 0, 0, 1)]
    return half(sum(fine[j][i] for j in ys for i in xs) / 16)


def fused(values):
    """One channel of the two-bank tile. Record missing or duplicate writes."""
    h, w = len(values), len(values[0])
    lh, lw = (h + 1) // 2, (w + 1) // 2
    fine = [[None] * w for _ in range(h)]
    lower = [[None] * lw for _ in range(lh)]
    for gy in range((lh + 7) // 8):
        for gx in range((lw + 7) // 8):
            tile = [None] * (SIDE * SIDE)
            for lane in range(64):
                for k in range(lane, SIDE * SIDE, 64):
                    i, j = k % SIDE - 1, k // SIDE - 1
                    x, y = TILE * gx + i, TILE * gy + j
                    tile[k] = half(values[min(max(y, 0), h - 1)][min(max(x, 0), w - 1)])
                    if i >= 0 and j >= 0 and x < w and y < h:
                        if fine[y][x] is not None:
                            raise AssertionError("overlapping fine stores")
                        fine[y][x] = tile[k]

            def row(index):
                return (tile[index - 1] + 2 * tile[index] + tile[index + 1]) / 4

            for lane in range(64):
                i, j = lane % 8, lane // 8
                x, y = gx * 8 + i, gy * 8 + j
                if x < lw and y < lh:
                    m = (2 * j + 1) * SIDE + 2 * i + 1
                    if m - SIDE - 1 < 0 or m + SIDE + 1 >= len(tile):
                        raise AssertionError("invalid halo")
                    lower[y][x] = half((row(m - SIDE) + 2 * row(m) + row(m + SIDE)) / 4)
    return fine, lower


class DeckSearch(unittest.TestCase):
    def test_fused_matches_separate_levels(self):
        # Levels 2 and 3 at 1152x720 and 1280x800, plus partial edge groups.
        rng = random.Random(60)
        for w, h in ((288, 180), (320, 200), (128, 64), (129, 65), (143, 79)):
            with self.subTest(width=w, height=h):
                values = [[rng.random() for _ in range(w)] for _ in range(h)]
                fine, lower = fused(values)
                expected = [[half(v) for v in row] for row in values]
                self.assertEqual(fine, expected)
                for y, row in enumerate(lower):
                    self.assertEqual(row, [reference(expected, x, y) for x in range((w + 1) // 2)])

    def test_pyramid_reuse(self):
        # Both writes to A must be suppressed in the B-only specialization.
        self.assertIn("const bool both = (DF_OPTS & 2) == 0;", ADDED)
        for target in ("outA", "flowO0"):
            self.assertIn(f"if (both) imageStore({target},", ADDED)
        self.assertIn("17, PyramidBank(a_bank, next)", ADDED)
        self.assertIn("18, PyramidBank(1u - a_bank, next)", ADDED)
        self.assertIn("l > 1 && l + 1 < levels_.size()", ADDED)

    def test_checker(self):
        self.assertIn("int q = k + k / BW;", ADDED)
        self.assertIn("have_last_ && pyramid_reuse_", ADDED)
        self.assertIn("l == int(finest_) && patch.c[1] == 2", ADDED)
        self.assertIn("(pc.c.z & 4) != 0 && pc.c.y == 2 && it == 0", ADDED)
        self.assertIn("if (sparse) continue;", ADDED)
        self.assertIn("if (!sparse && dot(du, du)", ADDED)
        for lanes in (8, 16):
            bw = 4 if lanes == 8 else 2
            lx = 8 // bw
            taps = []
            for lane in range(lanes):
                for k in range(0, 64 // lanes, 2):
                    q = k + k // bw
                    taps.append((bw * (lane % lx) + q % bw, 2 * (lane // lx) + q // bw))
            self.assertCountEqual(taps, [(x, y) for y in range(8) for x in range(8) if (x + y) % 2 == 0])

    def test_uniform_luma_change(self):
        # A subset with nonzero mean gradient must not turn exposure into motion.
        self.assertIn("grad.xy * (chk.z / max(chk.w, 1e-6))", ADDED)
        weights = [1 + (i % 7) for i in range(32)]
        gradient = [i / 17 - 0.5 for i in range(32)]
        delta = 0.04
        raw = sum(w * g * delta for w, g in zip(weights, gradient))
        mean = sum(w * delta for w in weights) / sum(weights)
        corrected = 2 * (raw - sum(w * g for w, g in zip(weights, gradient)) * mean)
        self.assertGreater(abs(raw), 0.01)
        self.assertAlmostEqual(corrected, 0.0)

    def test_cut_precedes_camera_and_resets_motion(self):
        # CleanBuf's 64-byte header includes the camera word and the cut flag.
        # The six lit-pixel sums immediately after it must also be initialized.
        clear = int(re.search(r"early \? (\d+) : 64, 0\);", ADDED)[1])
        self.assertGreaterEqual(clear, 64 + 6 * 4)
        self.assertLess(ADDED.index("if (early) RecordCut(cmd, true);"), ADDED.index("cam.b[0]"))
        self.assertIn("if (product_ && !early) RecordCut(cmd, first);", ADDED)
        self.assertIn("if ((pc.c.z & 2) != 0 && c_cut != 0) return;", ADDED)
        self.assertIn("flow[fo + y * w + x] = vec2(0.0);", ADDED)
        self.assertIn("if (pc.c.y != 0) store_flow_t(d, x, y, vec2(0.0));", ADDED)


if __name__ == "__main__":
    unittest.main()
