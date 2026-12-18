"""Check tst_animated_images output with Pillow's APNG and libwebp decoders."""

import sys
from pathlib import Path

from PIL import Image

folder = Path(sys.argv[1])
expected = [(255, 0, 0, 128)] * 2 + [(0, 0, 0, 0), (0, 0, 255, 255), (0, 0, 0, 0)]
for extension in ("apng", "webp"):
    for suffix, loop in (("", 1), ("-loop", 0)):
        path = folder / f"動画{suffix}.{extension}"
        with Image.open(path) as animation:
            assert animation.n_frames == 5 and animation.size == (64, 48)
            assert animation.info["loop"] == loop
            elapsed = 0
            for index, colour in enumerate(expected):
                animation.seek(index)
                frame = animation.convert("RGBA")
                elapsed += animation.info["duration"]
                assert frame.getpixel((32, 24)) == colour
                assert frame.getpixel((0, 0))[3] == 0
                assert abs(elapsed - (index + 1) * 1000 / 24) <= 0.501
                if not colour[3]:
                    assert frame.getbbox() is None
            print(path.name, animation.n_frames, "frames", elapsed, "ms")
