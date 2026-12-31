# SPDX-License-Identifier: Apache-2.0
"""Optional holdout test for Real first. Feed only the two real images to Vulkan.
Add thin strands to a temporary copy of the existing game and score its dumps
against a half-step reference. Never modify the packaged test scene.
"""
import argparse
from hashlib import sha256
from pathlib import Path
from statistics import mean

MARK = "      if (motion_test && t >= 26)"
STRANDS = """      if (motion_test && x >= box + 120 && x < box + 140 &&
          y >= height / 3 + 70 && y < height / 3 + 94 && (y - height / 3 - 70) % 4 == 0)
        r = 250, g = 205, b = 30;
"""


def instrument(source, odd_cycle=False):
    if source.count(MARK) != 1 or STRANDS in source:
        raise ValueError("Expected an unmodified layer/tests/test_game.cpp")
    # One extra static frame after the cut changes which real pairs get
    # predicted each lap at 40 -> 60, independent of the startup phase.
    if odd_cycle:
        if source.count("int(frame % 36)") != 1:
            raise ValueError("Expected a 36-frame motion cycle")
        source = source.replace("int(frame % 36)", "int(frame % 37)")
    return source.replace(MARK, STRANDS + MARK)


def read(path):
    header, pixels = path.read_bytes().split(b"\n", 1)
    w, h = map(int, header.split()[1:3])
    assert len(pixels) == 3 * w * h and (w, h) == (640, 360)
    return pixels


def pixel(image, x, y):
    i = 3 * ((120 + y) * 640 + x)
    return image[i:i + 3]


def locate(image):
    return next((x for x in range(300) if pixel(image, x, 60)[0] > 145), None)


def reference(left, x, y):
    if 152 <= x < 154 and 10 <= y < 45:
        return (255, 255, 255)
    if left is None:
        return (20, 44, 190)
    dx = x - left
    if 0 <= dx < 120:
        return (250, 230 if ((dx // 15 + y // 15) & 1) else 160, 30)
    if 120 <= dx < 140 and y in range(70, 94, 4):
        return (250, 205, 30)
    return (40 + ((x * 7) ^ ((y + 120) * 5)) % 40, 50 + x * 60 // 640, 60 + (y + 120) * 60 // 360)


def pairs(folder):
    for file in sorted(folder.glob("gen*.ppm")):
        suffix = file.name[3:]
        a, b = (read(folder / (name + suffix)) for name in ("previous", "source"))
        yield file, a, b, (sha256(a).digest(), sha256(b).digest())


def score(folder, match=None):
    errors = {k: [] for k in ("stroke", "strand", "edge", "revealed", "cut")}
    # Use the same real inputs exactly once on both sides, regardless of
    # how many repeats or drops occurred while recording large dumps.
    common = {key for _, _, _, key in pairs(match)} if match else None
    for file, a, b, key in pairs(folder):
        if common is not None:
            if key not in common:
                continue
            common.remove(key)
        predicted = read(file)
        first, last = locate(a), locate(b)
        if first is None:
            continue
        if last is not None and abs(last - first) != 8:
            continue
        # Constant velocity for one half-step. A hard cut has already occurred
        # in B, so a correct prediction suppresses motion history entirely.
        future = None if last is None else last + (last - first) // 2

        def region(name, xs, ys):
            diff = 0
            for y in ys:
                for x in xs:
                    p = pixel(predicted, x, y)
                    target = reference(future, x, y)
                    diff += sum(abs(u - v) for u, v in zip(p, target))
            errors[name].append(diff / (len(xs) * len(ys) * 3))

        region("stroke", range(152, 154), range(10, 45))
        if last is None:
            region("cut", range(first, first + 140), range(120))
            continue
        if pixel(b, last + 129, 70)[0] < 225:
            raise ValueError("Missing strands in input scene")
        region("strand", range(future + 120, future + 140), range(70, 94, 4))
        leading = future + 120 if future > last else future
        trailing = last if future > last else future + 120
        region("edge", range(leading - 4, leading + 4), range(46, 68))
        region("revealed", range(trailing, trailing + 4), range(46, 68))
    if min(map(len, errors.values())) < 1 or len(errors["edge"]) < 10:
        raise ValueError("Not enough motion/cut pairs")
    for k, values in errors.items():
        print(f"{k},{len(values)},{mean(values):.4f},{max(values):.4f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prepare", type=Path, help="new temporary scene .cpp outside the source tree")
    parser.add_argument("--odd-cycle", action="store_true", help="advance prediction parity each lap at 40 fps")
    parser.add_argument("--score", type=Path, help="folder with gen, source and previous PPM images")
    parser.add_argument("--match", type=Path, help="use only distinct input pairs also present here")
    args = parser.parse_args()
    if args.odd_cycle and not args.prepare:
        parser.error("--odd-cycle requires --prepare")
    if args.prepare:
        game = Path(__file__).resolve().parents[1] / "layer/tests/test_game.cpp"
        with args.prepare.open("x", encoding="utf-8") as output:
            output.write(instrument(game.read_text(encoding="utf-8"), args.odd_cycle))
    elif args.score:
        print("region,pairs,mean_abs_error,max_pair_mean_abs_error")
        score(args.score, args.match)
    else:
        parser.error("select --prepare or --score")
