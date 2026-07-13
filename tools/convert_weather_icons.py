#!/usr/bin/env python3
"""Convert transparent weather PNGs into fixed-size RGB565 masked sprites."""

from pathlib import Path
import struct

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
OUTPUT = ASSETS / "icons"
ICON_NAMES = ("sun", "rain", "cloudy", "snow", "thunder")
CANVAS_SIZE = 76
CONTENT_SIZE = 72
ALPHA_THRESHOLD = 32


def convert_icon(name: str) -> None:
    source_path = ASSETS / f"{name}.png"
    image = Image.open(source_path).convert("RGBA")
    alpha_bbox = image.getchannel("A").getbbox()
    if alpha_bbox is None:
        raise ValueError(f"{source_path} contains no visible pixels")

    image = image.crop(alpha_bbox)
    image.thumbnail((CONTENT_SIZE, CONTENT_SIZE), Image.Resampling.NEAREST)

    canvas = Image.new("RGBA", (CANVAS_SIZE, CANVAS_SIZE), (0, 0, 0, 0))
    offset = ((CANVAS_SIZE - image.width) // 2, (CANVAS_SIZE - image.height) // 2)
    canvas.alpha_composite(image, offset)

    pixels = list(canvas.get_flattened_data())
    rgb565 = bytearray()
    mask = bytearray((CANVAS_SIZE * CANVAS_SIZE + 7) // 8)
    for index, (red, green, blue, alpha) in enumerate(pixels):
        color = ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3)
        rgb565.extend(struct.pack("<H", color))
        if alpha >= ALPHA_THRESHOLD:
            mask[index // 8] |= 0x80 >> (index % 8)

    output_path = OUTPUT / f"{name}.sprite"
    output_path.write_bytes(b"WIC1" + struct.pack("<HH", CANVAS_SIZE, CANVAS_SIZE) + rgb565 + mask)
    print(f"{source_path.name}: {image.width}x{image.height} visible content -> {output_path}")


def main() -> None:
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for name in ICON_NAMES:
        convert_icon(name)


if __name__ == "__main__":
    main()
