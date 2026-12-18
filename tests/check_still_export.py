"""Decode samples from WP_SAMPLE_DIR with Pillow, independently of the Qt writers."""

from pathlib import Path
import sys

from PIL import Image

folder = Path(sys.argv[1])
for extension in ("webp", "bmp"):
    with Image.open(folder / f"空 白.{extension}") as image:
        assert image.format == extension.upper()
        assert image.size == (33, 25)
        if extension == "webp":
            assert image.n_frames == 1
            assert image.getpixel((0, 0))[3] == 0
            assert image.getpixel((16, 12)) == (255, 0, 0, 128)
        else:
            assert image.mode == "RGB"
            assert image.getpixel((0, 0)) == (0, 255, 0)
            assert image.getpixel((16, 12)) == (128, 127, 0)
