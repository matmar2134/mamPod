# Draws the artwork for the Windows installer from the app icon.
#
#   python scripts/make-installer-art.py
#
# Writes installer/dialog.bmp (welcome and finish pages, 493x312) and
# installer/banner.bmp (top strip of the other pages, 493x58). Needs Pillow
# and the Segoe UI fonts that ship with Windows.
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ICON = Image.open(ROOT / "resources/icons/mamPod-256.png").convert("RGBA")
FONTS = Path("C:/Windows/Fonts")

NAVY_TOP = (37, 39, 56)
NAVY_BOTTOM = (18, 19, 28)
PURPLE = (150, 92, 235)
PANEL_WIDTH = 164  # the page text starts just right of this


def gradient(size, top, bottom):
    width, height = size
    image = Image.new("RGB", size)
    draw = ImageDraw.Draw(image)
    for y in range(height):
        t = y / max(1, height - 1)
        colour = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
        draw.line([(0, y), (width, y)], fill=colour)
    return image


def icon(size):
    return ICON.resize((size, size), Image.LANCZOS)


def dialog():
    image = Image.new("RGB", (493, 312), "white")
    panel = gradient((PANEL_WIDTH, 312), NAVY_TOP, NAVY_BOTTOM)
    # A soft purple glow behind the icon.
    glow = Image.new("L", panel.size, 0)
    ImageDraw.Draw(glow).ellipse([PANEL_WIDTH // 2 - 70, 40, PANEL_WIDTH // 2 + 70, 180], fill=70)
    from PIL import ImageFilter
    glow = glow.filter(ImageFilter.GaussianBlur(28))
    panel = Image.composite(Image.new("RGB", panel.size, PURPLE), panel, glow)
    mark = icon(96)
    panel.paste(mark, ((PANEL_WIDTH - 96) // 2, 62), mark)
    draw = ImageDraw.Draw(panel)
    name = ImageFont.truetype(str(FONTS / "seguisb.ttf"), 22)
    tagline = ImageFont.truetype(str(FONTS / "segoeui.ttf"), 12)
    draw.text((PANEL_WIDTH / 2, 178), "mamPod", font=name, fill="white", anchor="ma")
    draw.text((PANEL_WIDTH / 2, 208), "Your iPod, your music", font=tagline, fill=(176, 170, 200), anchor="ma")
    image.paste(panel, (0, 0))
    ImageDraw.Draw(image).line([(PANEL_WIDTH, 0), (PANEL_WIDTH, 311)], fill=PURPLE, width=2)
    return image


def banner():
    image = Image.new("RGB", (493, 58), "white")
    mark = icon(42)
    image.paste(mark, (493 - 42 - 10, 8), mark)
    return image


if __name__ == "__main__":
    dialog().save(ROOT / "installer/dialog.bmp")
    banner().save(ROOT / "installer/banner.bmp")
    print("Wrote installer/dialog.bmp and installer/banner.bmp")
