# Draws the program icon: a sound wave whose middle reads as a "W", on a dark
# rounded square. Writes wwiser_tools.ico (16..256 px) and wwiser_tools.svg.
#
#   python resources/icon/make_icon.py
#
# Needs Pillow. The small sizes are drawn separately: no tails, thicker line.

import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)
SUPERSAMPLE = 8

# Geometry on a 256 px grid.
PLATE = (12, 12, 244, 244)
PLATE_RADIUS = 54
BACKGROUND = ((0x2B, 0x2F, 0x3A), (0x14, 0x16, 0x1C))  # top, bottom
RIM = (255, 255, 255, 22)
WAVE_COLORS = ((0xFF, 0xC4, 0x57), (0xFF, 0x5E, 0x3A))  # left, right

WAVE = [(36, 140), (60, 140), (80, 78), (104, 182), (128, 108),
        (152, 182), (176, 78), (196, 140), (220, 140)]
WAVE_WIDTH = 22
# Small sizes: only the "W", wider and bolder so it survives 16 px.
LETTER = [(46, 70), (85, 190), (128, 102), (171, 190), (210, 70)]
LETTER_WIDTH = 34


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def vertical_gradient(size, top, bottom):
    column = Image.new("RGB", (1, size))
    for y in range(size):
        column.putpixel((0, y), lerp(top, bottom, y / (size - 1)))
    return column.resize((size, size))


def horizontal_gradient(size, left, right):
    row = Image.new("RGB", (size, 1))
    for x in range(size):
        row.putpixel((x, 0), lerp(left, right, x / (size - 1)))
    return row.resize((size, size))


def stroke_mask(size, points, width):
    scale = size / 256
    mask = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(mask)
    scaled = [(x * scale, y * scale) for x, y in points]
    w = width * scale
    draw.line(scaled, fill=255, width=round(w), joint="curve")
    for x, y in (scaled[0], scaled[-1]):
        draw.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)
    return mask


def plate_mask(size):
    scale = size / 256
    mask = Image.new("L", (size, size), 0)
    box = tuple(v * scale for v in PLATE)
    ImageDraw.Draw(mask).rounded_rectangle(box, PLATE_RADIUS * scale, fill=255)
    return mask


def render(pixels):
    small = pixels <= 24
    size = pixels * SUPERSAMPLE
    scale = size / 256

    icon = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    plate = plate_mask(size)
    icon.paste(vertical_gradient(size, *BACKGROUND), (0, 0), plate)

    if not small:
        rim = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        box = tuple(v * scale for v in PLATE)
        ImageDraw.Draw(rim).rounded_rectangle(box, PLATE_RADIUS * scale, outline=RIM,
                                              width=max(1, round(2 * scale)))
        icon.alpha_composite(rim)

    points, width = (LETTER, LETTER_WIDTH) if small else (WAVE, WAVE_WIDTH)
    icon.paste(horizontal_gradient(size, *WAVE_COLORS), (0, 0), stroke_mask(size, points, width))
    return icon.resize((pixels, pixels), Image.LANCZOS)


# --- .ico: BMP entries below 256 px (every reader knows them), PNG at 256. ---

def bmp_entry(image):
    w, h = image.size
    header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    rows = []
    for y in reversed(range(h)):
        row = bytearray()
        for x in range(w):
            r, g, b, a = image.getpixel((x, y))
            row += bytes((b, g, r, a))
        rows.append(bytes(row))
    mask_stride = ((w + 31) // 32) * 4
    mask = bytes(mask_stride * h)  # the alpha channel decides; AND mask stays clear
    return header + b"".join(rows) + mask


def png_entry(image):
    out = io.BytesIO()
    image.save(out, format="PNG", optimize=True)
    return out.getvalue()


def write_ico(path, images):
    entries = [png_entry(im) if im.size[0] >= 256 else bmp_entry(im) for im in images]
    data = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for image, entry in zip(images, entries):
        w = image.size[0]
        data += struct.pack("<BBBBHHII", w % 256, w % 256, 0, 0, 1, 32, len(entry), offset)
        offset += len(entry)
    path.write_bytes(data + b"".join(entries))


# --- .svg with the same geometry, for editing and large renders. ---

def write_svg(path):
    def hex_color(c):
        return "#%02X%02X%02X" % c

    x0, y0, x1, y1 = PLATE
    wave = " ".join(f"{x},{y}" for x, y in WAVE)
    path.write_text(f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
  <defs>
    <linearGradient id="plate" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="{hex_color(BACKGROUND[0])}"/>
      <stop offset="1" stop-color="{hex_color(BACKGROUND[1])}"/>
    </linearGradient>
    <linearGradient id="wave" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="{hex_color(WAVE_COLORS[0])}"/>
      <stop offset="1" stop-color="{hex_color(WAVE_COLORS[1])}"/>
    </linearGradient>
  </defs>
  <rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{y1 - y0}" rx="{PLATE_RADIUS}" fill="url(#plate)"
        stroke="#FFFFFF" stroke-opacity="{RIM[3] / 255:.2f}" stroke-width="2"/>
  <polyline points="{wave}" fill="none" stroke="url(#wave)" stroke-width="{WAVE_WIDTH}"
            stroke-linecap="round" stroke-linejoin="round"/>
</svg>
""", encoding="utf-8")


def main():
    images = [render(size) for size in SIZES]
    write_ico(HERE / "wwiser_tools.ico", images)
    write_svg(HERE / "wwiser_tools.svg")


if __name__ == "__main__":
    main()
