"""Lantern Reef. Original 30 s drawing benchmark. Requires Pillow, FFmpeg and check_mcp.py."""

import base64
import hashlib
import io
import json
from math import pi, sin, cos
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import time

from PIL import Image
from check_mcp import run


class Art:
    def __init__(self):
        self.lines = []
        self.ink = None

    def path(self, ink, *points, verb="F"):
        if self.ink != ink:
            self.lines.append("col #" + ink)
            self.ink = ink
        self.lines.append(verb + " " + " ".join(str(round(p)) for p in points))

    def oval(self, ink, x, y, w, h):
        self.path(ink, x - w, y - h, x + w, y + h, verb="O")

    def __str__(self):
        return "\n".join(self.lines)


def mix(a, b, t):
    return "".join(
        f"{round(int(a[i:i+2],16)*(1-t)+int(b[i:i+2],16)*t):02x}" for i in (0, 2, 4)
    )


def fish(t, gold):
    """Overlapping planes of the tail, fins, trunk, gill, iris and reflected light."""
    art = Art()
    p, o = art.path, art.oval
    dark, red, amber, glow, white = (
        ("822648", "ee5440", "ff9633", "ffd375", "fff1c5")
        if gold
        else ("314184", "7157c2", "b1a1fa", "ffc3dc", "fff7ed")
    )
    a, b, c = 19 * sin(t), 12 * sin(t - 0.85), 8 * cos(t)
    # Long split tail with a delayed wave across the outer lobes.
    p(
        dark,
        117,
        102,
        79,
        85 + b,
        50,
        48 + a,
        11,
        26 + a,
        32,
        74 + a,
        58,
        108 + b,
        29,
        146 + a,
        8,
        197 + a,
        54,
        175 + a,
        75,
        151 + b,
        116,
        129,
    )
    p(
        red,
        108,
        110,
        79,
        86 + b,
        48,
        48 + a,
        12,
        26 + a,
        38,
        72 + a,
        74,
        113 + b,
        40,
        150 + a,
        8,
        197 + a,
        50,
        166 + a,
        86,
        133 + b,
        114,
        123,
    )
    p(amber, 108, 114, 73, 90 + b, 44, 54 + a, 12, 26 + a, 50, 49 + a, 84, 88 + b)
    p(glow, 109, 119, 69, 142 + b, 35, 178 + a, 63, 144 + b, 83, 126 + b)
    p(white, 12, 26 + a, 50, 48 + a, 68, 74 + b, 44, 53 + a)
    p(red, 119, 92, 123, 58 + c, 104, 29 + c, 157, 47 + c, 193, 77, 198, 99)
    p(glow, 104, 29 + c, 153, 43 + c, 193, 77, 149, 54 + c)
    p(dark, 165, 152, 142, 191 - c, 192, 174, 214, 140)
    p(amber, 166, 153, 142, 191 - c, 172, 160)
    p(
        amber,
        81,
        107 + b / 2,
        107,
        98,
        140,
        75,
        171,
        65,
        209,
        66,
        245,
        78,
        268,
        105,
        278,
        117,
        261,
        139,
        230,
        158,
        188,
        166,
        149,
        155,
        113,
        132,
        81,
        124 + b / 2,
    )
    o(amber, 194, 114, 76, 51)
    p(
        red,
        85,
        118 + b / 2,
        122,
        111,
        181,
        130,
        227,
        125,
        265,
        117,
        260,
        141,
        222,
        161,
        188,
        166,
        149,
        155,
        114,
        132,
        85,
        124 + b / 2,
    )
    p(
        white,
        120,
        133,
        164,
        147,
        201,
        148,
        228,
        140,
        265,
        130,
        252,
        146,
        225,
        160,
        187,
        166,
        151,
        155,
    )
    p(glow, 105, 101, 139, 75, 173, 64, 203, 63, 238, 73, 253, 85, 203, 74, 164, 79)
    p(white, 129, 84, 166, 66, 202, 62, 218, 68, 181, 69, 161, 74)
    # Curved facial markings and near fin.
    p(red, 180, 74, 207, 72, 233, 80, 210, 88, 211, 107, 193, 114, 191, 90)
    p(dark, 207, 102, 206, 127, 216, 140, 204, 132, 200, 120)
    p(dark, 189, 121, 170, 129, 143, 135 + c, 124, 151 + c, 165, 154 + c, 191, 136)
    p(red, 189, 121, 163, 124 + c, 142, 132 + c, 123, 151 + c, 163, 149 + c, 186, 135)
    p(glow, 189, 121, 156, 123 + c, 123, 151 + c, 153, 134 + c)
    for x, y in ((131, 104), (143, 94), (154, 111), (166, 89), (174, 105), (192, 82)):
        o(glow, x, y, 3, 5)
    o(white, 239, 108, 15, 23)
    o(dark, 240, 109, 12, 20)
    o("162039", 242, 109, 9, 17)
    o("ffffff", 245, 101, 4, 6)
    o(glow, 237, 120, 2, 3)
    p(dark, 277, 117, 267, 126, 256, 123, 266, 130, 274, 126)
    return art


def variant(name, original, next_pose):
    """Share a single adjustment for points that move together."""
    channels = {}
    idx = 0
    for line, other in zip(original.lines, next_pose.lines, strict=True):
        if line.startswith("col"):
            assert line == other
            continue
        a, b = line.split(), other.split()
        assert a[0] == b[0] and len(a) == len(b)
        for i, (x, y) in enumerate(zip(a[1:], b[1:])):
            if i % 2 == 0:
                idx += 1
            if x != y:
                channels.setdefault(("xy"[i % 2], int(y) - int(x)), []).append(str(idx))
    return f"vary {name} " + " ".join(
        f"{axis}{','.join(points)}={delta}"
        for (axis, delta), points in channels.items()
    )


def scripts(explicit=False):
    rng = random.Random(341)
    yield "scene 960 540 24 720"
    sea = Art()
    for y in range(0, 1000, 10):
        col = (
            mix("71e4d6", "135d83", y / 500)
            if y < 500
            else mix("135d83", "0d2148", (y - 500) / 500)
        )
        sea.path(col, 0, max(0, y - 1), 1000, max(0, y - 1), 1000, y + 10, 0, y + 10)
    for i in range(80):
        x, y, r = rng.randint(5, 995), rng.randint(5, 680), rng.choice((1, 1, 2, 3))
        sea.oval(mix("b6fff2", "287599", y / 700), x, y, r, 1.6 * r)
    yield f"ly+ Lagoon\n{sea}"
    yield "hold 720"

    # Sun shafts, caustic surface ripples and fluctuating light.
    rays = Art()
    for x, w in [
        (235, 18),
        (270, 85),
        (393, 32),
        (438, 8),
        (690, 96),
        (797, 13),
        (835, 28),
    ]:
        rays.path("ccfff4", x, 0, x + w, 0, x + w - 145, 880, x - 220, 880)
    for i in range(46):
        x, y = rng.randint(60, 940), rng.randint(8, 90)
        rays.oval("ffffff", x, y, rng.randint(5, 60), rng.randint(1, 6))
    yield f"ly+ Sunbeams\n{rays}"
    yield "hold 720"
    for i in range(13):
        f = min(720, 60 * i + 1)
        yield f"key {f} opacity {9 if i%2 else 17}"
        yield f"key {f} x {round(28*sin(i))}"

    # Reusable fans of ribbon kelp, with distinct silhouettes at three depths.
    for j, (shade, lit) in enumerate(
        [("166484", "207894"), ("104466", "135577"), ("091e3b", "0d3051")]
    ):
        kelp = Art()
        for i in range(7):
            x = 50 + i * 18
            y = rng.randint(10, 235)
            bend = 30 * sin(i + 1)
            kelp.path(
                shade,
                100,
                460,
                x - 17,
                342,
                x + bend - 10,
                y + 65,
                x,
                y,
                x + bend + 17,
                y + 75,
                x + 10,
                334,
                128,
                460,
            )
            kelp.path(
                lit,
                100,
                460,
                x,
                340,
                x + bend - 3,
                y + 66,
                x,
                y,
                x + bend + 6,
                y + 66,
                x + 3,
                333,
            )
        yield f"def k{j}\n{kelp}"
        reef = Art()
        for i in range(35):
            x = rng.randint(42, 958)
            y = min(940, 800 + 65 * j + rng.randint(-60, 80) - 110 * cos(x / 160))
            reef.oval(shade, x, y, 41, 60)
            reef.path(shade, x - 40, y, x + 40, y, x + 40, 1000, x - 40, 1000)
        layer = [f"ly+ Reef{j}", str(reef)]
        for x in [0, 70, 160, 290, 440, 530, 610, 695, 770]:
            scale = rng.randint(55, 90) if 200 < x < 700 else rng.randint(85, 100)
            layer.append(f"use k{j} {x} {1000-round(scale*4.6)} {scale}")
        yield "\n".join(layer)
        yield "hold 720"
        for f, x in [(1, 0), (361, -12 * (j + 1)), (720, 0)]:
            yield f"key {f} x {x}"
    # Distant shoal and rising oxygen trails.
    shoal = Art()
    for i in range(27):
        x, y = rng.randint(42, 460), rng.randint(205, 400)
        shoal.oval("26799a", x, y, 12, 8)
        shoal.path("26799a", x - 6, y, x - 18, y - 9, x - 18, y + 9)
    yield f"ly+ Shoal\n{shoal}"
    yield "hold 720"
    yield "key 1 x -450 linear"
    yield "key 720 x 990"
    bubbles = Art()
    for i in range(26):
        x, y = rng.randint(20, 980), rng.randint(15, 985)
        r = rng.randint(3, 8)
        bubbles.oval("b1f1ef", x, y, r, 1.75 * r)
        bubbles.oval("2e95ad", x, y, r - 1, 1.75 * r - 2)
        bubbles.oval("ffffff", x - 1, y - r, 1, 2)
    yield f"ly+ Air\n{bubbles}"
    yield "hold 720"
    yield "key 1 y 300 linear"
    yield "key 720 y -320"
    yield "key 1 opacity 60"

    for j, name in enumerate(("Iris", "Ember")):
        poses = [f"{name[0]}{i}" for i in range(16)]
        original = fish(0, j)
        yield f"def {poses[0]}\n{original}"
        for i, pose in enumerate(poses[1:], 1):
            shape = fish(i * pi / 8, j)
            if explicit:
                yield f"def {pose}\n{shape}"
            else:
                yield variant(pose + " " + poses[0], original, shape)
        yield f"seq {name} " + ",".join(poses)
        # Draw both animated characters into unique editable cells at every frame.
        for start in range(0, 720, 96):
            layer = f"ly+ {name}\n" if not start else ""
            yield f"{layer}fr {start+1}\ncycle {name} {min(96,720-start)} 350 375 0 0"
        size = 1 if j else 0.64
        for ch in ("sx", "sy"):
            yield f"key 1 {ch} {size}"
        for i, x in enumerate(
            (
                [-490, -240, -70, -12, 95, 210, 340, 445, 620]
                if j
                else [-290, -120, 10, 144, 215, 241, 268, 367, 526]
            )
        ):
            f = min(720, 90 * i + 1)
            yield f"key {f} x {x}"
            yield f"key {f} y {round(42*sin(i*1.65+j)+(-58 if not j else 28))}"
            yield f"key {f} rot {round(8*cos(i*1.65+j))}"
    # Foreground coral branches with golden polyps.
    coral = Art()
    for base in (12, 65, 750, 825, 862):
        for i in range(6):
            x = base + 20 * i
            y = rng.randint(645, 870)
            coral.path(
                "732f5c",
                base + 47,
                1000,
                x - 6,
                y + 100,
                x - 6,
                y,
                x + 8,
                y,
                x + 7,
                y + 100,
                base + 74,
                1000,
            )
            coral.path(
                "c55569", base + 52, 1000, x - 6, y + 100, x - 6, y, x, y, x, y + 100
            )
            coral.oval("ff9169", x, y, 8, 15)
            coral.oval("ffcb88", x - 2, y - 6, 5, 7)
    yield f"ly+ Lantern coral\nfr 1\n{coral}"
    yield "hold 720"
    for f, zoom, pan in [
        (1, 0.91, 0),
        (210, 0.78, -32),
        (380, 0.73, 13),
        (570, 0.83, 42),
        (720, 0.9, 0),
    ]:
        yield f"cam {f} sx {zoom}"
        yield f"cam {f} sy {zoom}"
        yield f"cam {f} x {pan}"


def benchmark(call, out, preview=False, explicit=False):
    start = time.perf_counter()
    source = list(scripts(explicit))
    replies = []
    for index, script in enumerate(source):
        try:
            replies.append(call("wp_do", script=script)["text"])
        except Exception:
            print("failed batch", index, script[:100])
            raise
    seconds = time.perf_counter() - start
    assert "24fps 720f" in call("wp_get")["text"]
    print(call("wp_get", what="layers")["text"], flush=True)
    print(
        len(source),
        "calls",
        sum(map(len, source)),
        "chars",
        round(seconds, 2),
        "s drawing",
        flush=True,
    )
    (out / "reef.json").write_text(json.dumps(dict(scripts=source, replies=replies)))
    hashes = []
    movie = None
    if not preview:
        movie = subprocess.Popen(
            [
                "ffmpeg",
                "-v",
                "error",
                "-y",
                "-f",
                "rawvideo",
                "-pix_fmt",
                "rgb24",
                "-s",
                "960x540",
                "-r",
                "24",
                "-i",
                "pipe:0",
                "-threads",
                "2",
                "-c:v",
                "libx264",
                "-preset",
                "veryfast",
                "-crf",
                "15",
                "-pix_fmt",
                "yuv420p",
                str(out / "reef.mp4"),
            ],
            stdin=subprocess.PIPE,
        )
    try:
        for f in ([301] if preview else range(1, 721, 4)):
            count = 1 if preview else 4
            shot = call("wp_see", frame=f, size=960, count=count)
            strip = Image.open(io.BytesIO(base64.b64decode(shot["data"]))).convert(
                "RGB"
            )
            assert strip.size == (960 * count, 540)
            for i in range(count):
                img = strip.crop((960 * i, 0, 960 * i + 960, 540))
                pixels = img.tobytes()
                hashes.append(hashlib.sha256(pixels).hexdigest())
                if f + i in (1, 121, 301, 481, 601, 720):
                    img.save(out / f"frame{f+i}.png")
                if movie:
                    movie.stdin.write(pixels)
    finally:
        if movie:
            movie.stdin.close()
            assert movie.wait(timeout=60) == 0
    if not preview:
        (out / "frames.sha256").write_text("\n".join(hashes) + "\n")
        assert len(set(hashes)) == 720, len(set(hashes))
        print(
            len(hashes),
            "distinct frames",
            round(time.perf_counter() - start, 2),
            "s including encode",
        )


if __name__ == "__main__":
    out = Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as home:
        run(
            sys.argv[1],
            sys.argv[2],
            "reef",
            home,
            out,
            lambda call: benchmark(
                call, out, "--preview" in sys.argv, "--explicit" in sys.argv
            ),
        )
