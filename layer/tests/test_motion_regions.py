# SPDX-License-Identifier: Apache-2.0
"""CPU checks for the prediction geometry. Run with python -B layer/tests/test_motion_regions.py.

These isolate the composition rules with exact integer motion. Optical flow
estimation, filtering and the compiled shader are exercised separately by run.py.
"""

import re
import unittest
from pathlib import Path


SHADER = (Path(__file__).parents[1] / "shaders/deck_predict.comp").read_text(encoding="utf-8")
REACH = int(re.search(r"const int reach = (\d+);", SHADER)[1])
WIDTH, HEIGHT = 80, 28
BODY, HAIR, TEXT, BACKGROUND, CUT = 130, 95, 255, 24, 65


def draw(left):
    """Thin hair, solid silhouette and fixed one- and two-pixel text strokes."""
    def pixel(x, y):
        if y in (4, 6, 7, 8, 9) and x in (33, 38, 39):
            return TEXT
        if left is None:
            return CUT
        if left <= x < left + 24 and 2 <= y < 25:
            return BODY
        if left + 24 <= x < left + 32 and y in (12, 14, 16):
            return HAIR
        return BACKGROUND

    return [[pixel(x, y) for x in range(WIDTH)] for y in range(HEIGHT)]


def compose(a, b):
    """1-D transport model at 30→60 FPS, with a segmented horizontal translation."""
    if b[0][0] != a[0][0]:  # simulated cut flag
        return b
    delta = b[20].index(BODY) - a[20].index(BODY)
    assert abs(delta) == 8

    def predict(x, y):
        now = b[y][x]
        source = x - delta // 2
        if not 0 <= source < WIDTH:
            return now
        warped = b[y][source]

        # Fixed, high-contrast stroke at either end of the warp.
        def fixed(i):
            return a[y][i] == b[y][i] and any(
                0 <= j < WIDTH and min(abs(row[j] - b[y][i]) for row in (a[y], b[y])) > 107
                for j in (i - 1, i + 1))

        if fixed(x) or fixed(source):
            return now
        if now not in (BODY, HAIR):
            if warped not in (BODY, HAIR) or not any(
                    0 <= i < WIDTH and b[y][i] in (BODY, HAIR) for i in (x - REACH, x + REACH)):
                return now
        # Either a verified source or an outgoing silhouette that exposes background.
        if ((0 <= source - delta < WIDTH and a[y][source - delta] == warped)
                or (0 <= x - delta < WIDTH and a[y][x - delta] == now)):
            return warped
        return now

    return [[predict(x, y) for x in range(WIDTH)] for y in range(HEIGHT)]


class MotionRegions(unittest.TestCase):
    def test_flow_classification_covers_each_texel_once(self):
        self.assertIn("i < span.x * span.y; i += 64", SHADER)
        self.assertIn("ivec2(i % span.x, i / span.x)", SHADER)
        for width, height in ((1152, 720), (1280, 800), (639, 357), (47, 25)):
            for scale in (1, 2, 4, 8):
                for x in (0, 8, 16, (width - 1) // 8 * 8):
                    for y in (0, 8, (height - 1) // 8 * 8):
                        lo = [max(0, p - REACH) // scale for p in (x, y)]
                        hi = [min((p + 7 + REACH + scale - 1) // scale, extent // scale - 1)
                              for p, extent in ((x, width), (y, height))]
                        cols, rows = (end - start + 1 for start, end in zip(lo, hi))
                        taps = [(lo[0] + i % cols, lo[1] + i // cols)
                                for lane in range(64) for i in range(lane, rows * cols, 64)]
                        self.assertCountEqual(taps, [(u, v) for u in range(lo[0], hi[0] + 1)
                                                   for v in range(lo[1], hi[1] + 1)])

    def test_mask_needs_local_contrast_and_a_matching_real(self):
        self.assertIn("edge <= 0.0", SHADER)
        self.assertIn("pc.c.w == 0", SHADER)
        self.assertIn("cells[w*h + cell.y*w + cell.x]", SHADER)

        def hold(prev, curr, neighbours, weight):
            if abs(prev - curr) >= 0.012:
                return False
            contrast = max(min(abs(curr-a), abs(curr-b)) for a, b in neighbours)
            return contrast > 0.22 and weight >= 0.96

        # Solid body with the same colour in both real frames. The edge
        # exists only in B. A high cell weight must not pin the silhouette.
        self.assertFalse(hold(0.91, 0.91, [(0.91, 0.91), (0.91, 0.20)], 1))
        # A fixed translucent stroke over slowly moving scenery.
        self.assertTrue(hold(0.60, 0.61, [(0.32, 0.35), (0.40, 0.42)], 1))
        # A fade or a shadow crossing the stroke breaks agreement.
        self.assertFalse(hold(0.55, 0.61, [(0.29, 0.31)], 1))

    def test_cross_and_guidance_ambiguity(self):
        self.assertIn("crossError(point, candidate) + 0.025", SHADER)
        self.assertIn("total > 0.18", SHADER)
        # Similar luminance along the two tracks in a pan. Break ties
        # in favour of the shorter motion, including around a rotation.
        def replace(current, candidate):
            return sum(current) > sum(candidate) + 0.025

        self.assertFalse(replace([0.04] * 5, [0.036] * 5))
        self.assertTrue(replace([0, 0.3, 0.2, 0.1, 0.1], [0.04] * 5))

    def test_flow_footprint(self):
        # Check each axis independently. Their Cartesian product contains
        # every bilinear tap, including clamped probes on partial tiles.
        for size in (359, 640, 719, 720, 800, 1152, 1280):
            for scale in (2, 4, 8):
                last = (size - 1) // scale
                for origin in range(0, size, 8):
                    lo = max(origin - REACH, 0) // scale
                    hi = min((origin + 7 + REACH + scale - 1) // scale, last)
                    for x in range(origin, min(size, origin + 8)):
                        for offset in (-REACH, 0, REACH):
                            q = min(last, max(0, (x + offset) / scale))
                            self.assertTrue(lo <= q <= hi)

    def test_future_regions(self):
        for delta in (8, -8):
            left = 24
            a, b = draw(left - delta), draw(left)
            predicted = compose(a, b)
            # Render the 16.67 ms reference only after producing the prediction.
            future = draw(left + delta // 2)
            regions = {
                "text": [(x, y) for y in range(4, 10) for x in range(32, 43)],
                "hair": [(x, y) for y in range(11, 18) for x in range(44, 61)],
                "outline": [(x, 20) for edge in (left, left + 24) for x in range(edge - 5, edge + 5)],
                "revealed": [(x, 20) for x in range(WIDTH) if b[20][x] == BODY and future[20][x] == BACKGROUND],
            }
            for name, points in regions.items():
                with self.subTest(delta=delta, region=name):
                    self.assertTrue(points)
                    errors = sum(predicted[y][x] != future[y][x] for x, y in points)
                    repeated = sum(b[y][x] != future[y][x] for x, y in points)
                    if name == "text":
                        self.assertEqual(errors, 0)
                    else:
                        self.assertLess(errors, repeated)

    def test_cut(self):
        predicted = compose(draw(24), draw(None))
        self.assertEqual(predicted, draw(None))


if __name__ == "__main__":
    unittest.main()
