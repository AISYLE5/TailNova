"""Compile the monochrome desktop launcher resources; leave the original tray art untouched.

Development tool (Pillow); end-user builds consume the checked-in resources.
Android artwork is intentionally independent. No image editor, system settings
or third-party icon theme is required on an installed desktop.
"""
from pathlib import Path
from PIL import Image, ImageChops, ImageOps

ROOT = Path(__file__).resolve().parents[1]
PNG = ROOT / "desktop/linux/tailnova.png"
ICO = ROOT / "desktop/windows/app.ico"
SIZES = [(n, n) for n in (16, 20, 24, 32, 40, 48, 64, 128, 256)]


def verify(im):
    r, g, b, _ = im.convert("RGBA").split()
    assert ImageChops.difference(r, g).getbbox() is None
    assert ImageChops.difference(r, b).getbbox() is None


def main():
    with Image.open(PNG) as image:
        assert image.size == (512, 512)
        source = image.convert("RGBA")
    alpha = source.getchannel("A")
    gray = ImageOps.grayscale(source)
    mark = Image.merge("RGBA", (gray, gray, gray, alpha))
    verify(mark)
    mark.save(PNG, optimize=True)
    mark.save(ICO, sizes=SIZES)
    with Image.open(PNG) as installed:
        verify(installed)
        assert ImageChops.difference(alpha, installed.getchannel("A")).getbbox() is None
    with Image.open(ICO) as installed:
        assert set(SIZES) == installed.ico.sizes()
        for size in SIZES:
            verify(installed.ico.getimage(size))


if __name__ == "__main__":
    main()
