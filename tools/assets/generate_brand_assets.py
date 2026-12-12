"""Generate Mesh Precision Slate PNG ladder, wordmark/banner PNGs, and Windows .ico.

Renders master SVGs in plugin/assets/svg/ with headless Chrome (true RGBA
transparency) and packs a multi-resolution Windows .ico (16..256 px) using
optically tuned artwork for small taskbar/titlebar sizes (16, 24, 32 px) and
the machined master emblem for desktop/Explorer sizes (48, 64, 128, 256 px).

Run with:
    uv run --project tools/analysis --locked python tools/assets/generate_brand_assets.py
"""

from __future__ import annotations

import http.server
import io
import os
import shutil
import socketserver
import struct
import subprocess
import tempfile
import threading
from pathlib import Path

from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[2]
SVG_DIR = REPO_ROOT / "plugin" / "assets" / "svg"
ICON_DIR = REPO_ROOT / "plugin" / "assets" / "icons"

CHROME_CANDIDATES = [
    Path(r"C:\Program Files\Google\Chrome\Application\chrome.exe"),
    Path(r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"),
]


def find_browser() -> Path:
    for candidate in CHROME_CANDIDATES:
        if candidate.is_file():
            return candidate
    raise RuntimeError("Neither Google Chrome nor Microsoft Edge was found.")


class _QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, format: str, *args: object) -> None:
        return


def render_svg_to_png(
    browser: Path,
    profile_dir: Path,
    svg_path: Path,
    out_png: Path,
    width: int,
    height: int,
) -> None:
    svg_text = svg_path.read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory() as tmp_str:
        tmp = Path(tmp_str)
        html_path = tmp / "render.html"
        html_path.write_text(
            "<!DOCTYPE html><html><head><meta charset='utf-8'><style>"
            "html,body{margin:0;padding:0;background:transparent;overflow:hidden;}"
            f"svg{{display:block;width:{width}px;height:{height}px;}}"
            "</style></head><body>"
            f"{svg_text}"
            "</body></html>",
            encoding="utf-8",
        )

        handler = lambda *a, **kw: _QuietHandler(*a, directory=str(tmp), **kw)
        with socketserver.TCPServer(("127.0.0.1", 0), handler) as httpd:
            port = httpd.server_address[1]
            thread = threading.Thread(target=httpd.serve_forever, daemon=True)
            thread.start()
            try:
                cmd = [
                    str(browser),
                    "--headless=new",
                    "--no-sandbox",
                    "--disable-gpu",
                    f"--user-data-dir={profile_dir}",
                    "--default-background-color=00000000",
                    "--force-device-scale-factor=1",
                    "--hide-scrollbars",
                    f"--window-size={width},{height}",
                    f"--screenshot={out_png}",
                    f"http://127.0.0.1:{port}/render.html",
                ]
                proc = subprocess.run(
                    cmd,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    timeout=30,
                    check=True,
                )
                if proc.returncode != 0 or not out_png.is_file():
                    raise RuntimeError(f"Failed to render {svg_path.name}")
            finally:
                httpd.shutdown()

    # Ensure exact dimensions and RGBA mode
    with Image.open(out_png) as img:
        rgba = img.convert("RGBA")
        if rgba.size != (width, height):
            rgba = rgba.resize((width, height), Image.Resampling.LANCZOS)
        rgba.save(out_png, format="PNG", optimize=True)


def encode_ico_dib_frame(img: Image.Image) -> bytes:
    """Encode an RGBA image as a 32-bit BGRA bottom-up DIB + 1-bit AND mask."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    # BITMAPINFOHEADER (40 bytes); biHeight is doubled to include the AND mask.
    header = struct.pack(
        "<IIIHHIIIIII",
        40,
        w,
        h * 2,
        1,
        32,
        0,
        w * h * 4,
        0,
        0,
        0,
        0,
    )
    pixels = rgba.tobytes()
    xor_rows = bytearray()
    for y in range(h - 1, -1, -1):
        row_start = y * w * 4
        for x in range(w):
            i = row_start + x * 4
            r, g, b, a = pixels[i], pixels[i + 1], pixels[i + 2], pixels[i + 3]
            xor_rows.extend((b, g, r, a))

    # 1-bit AND mask, padded to 32-bit boundary per scanline, bottom-up.
    row_bytes = ((w + 31) // 32) * 4
    and_mask = bytearray(row_bytes * h)
    for y in range(h):
        src_y = h - 1 - y
        for x in range(w):
            a = pixels[(src_y * w + x) * 4 + 3]
            if a == 0:
                and_mask[y * row_bytes + (x // 8)] |= 0x80 >> (x % 8)

    return header + bytes(xor_rows) + bytes(and_mask)


def encode_ico_png_frame(img: Image.Image) -> bytes:
    buf = io.BytesIO()
    img.convert("RGBA").save(buf, format="PNG", optimize=True)
    return buf.getvalue()


def write_windows_ico(frames: list[tuple[int, Image.Image]], out_path: Path) -> None:
    """Write a multi-resolution Windows .ico (32-bit DIB for <=128, PNG for 256)."""
    payloads: list[tuple[int, bytes]] = []
    for size, img in frames:
        resized = img.resize((size, size), Image.Resampling.LANCZOS) if img.size != (size, size) else img
        data = encode_ico_png_frame(resized) if size >= 256 else encode_ico_dib_frame(resized)
        payloads.append((size, data))

    count = len(payloads)
    header = struct.pack("<HHH", 0, 1, count)
    offset = 6 + 16 * count
    entries = bytearray()
    blob = bytearray()

    for size, data in payloads:
        dim = 0 if size >= 256 else size
        entries.extend(struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset))
        blob.extend(data)
        offset += len(data)

    out_path.write_bytes(header + bytes(entries) + bytes(blob))


def main() -> None:
    browser = find_browser()
    ICON_DIR.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory() as profile_str:
        profile_dir = Path(profile_str)

        big_png = ICON_DIR / "mesh-icon-big.png"
        small_png = ICON_DIR / "mesh-icon-small.png"
        wordmark_dark_png = ICON_DIR / "mesh-wordmark-dark.png"
        wordmark_light_png = ICON_DIR / "mesh-wordmark-light.png"
        banner_png = ICON_DIR / "mesh-banner.png"

        # Render primary optical masters via headless Chrome
        render_svg_to_png(browser, profile_dir, SVG_DIR / "mesh-icon-master.svg", big_png, 1024, 1024)
        # Render small optical master at 256x256 first, then LANCZOS-downsample cleanly
        small_hi = profile_dir / "small-256.png"
        render_svg_to_png(browser, profile_dir, SVG_DIR / "mesh-icon-small.svg", small_hi, 256, 256)
        render_svg_to_png(browser, profile_dir, SVG_DIR / "mesh-wordmark-dark.svg", wordmark_dark_png, 1520, 360)
        render_svg_to_png(browser, profile_dir, SVG_DIR / "mesh-wordmark-light.svg", wordmark_light_png, 1520, 360)
        render_svg_to_png(browser, profile_dir, SVG_DIR / "mesh-banner.svg", banner_png, 1280, 640)

        master_img = Image.open(big_png).convert("RGBA")
        small_img = Image.open(small_hi).convert("RGBA")

        # Save JUCE ICON_SMALL (64x64 optically tuned for 16/24/32 Windows taskbar/titlebar)
        small_img.resize((64, 64), Image.Resampling.LANCZOS).save(small_png, format="PNG", optimize=True)

        # Full PNG export ladder
        small_sizes = [16, 24, 32]
        large_sizes = [48, 64, 128, 256, 512, 1024]

        ico_frames: list[tuple[int, Image.Image]] = []
        for s in small_sizes:
            im = small_img.resize((s, s), Image.Resampling.LANCZOS)
            im.save(ICON_DIR / f"mesh-icon-{s}.png", format="PNG", optimize=True)
            ico_frames.append((s, im))

        for s in large_sizes:
            im = master_img if s == 1024 else master_img.resize((s, s), Image.Resampling.LANCZOS)
            im.save(ICON_DIR / f"mesh-icon-{s}.png", format="PNG", optimize=True)
            if s <= 256:
                ico_frames.append((s, im))

        # Write multi-resolution Windows .ico (16, 24, 32, 48, 64, 128, 256)
        ico_path = ICON_DIR / "mesh.ico"
        write_windows_ico(ico_frames, ico_path)

    print(f"Generated brand package in {ICON_DIR}")
    for p in sorted(ICON_DIR.iterdir()):
        print(f"  {p.name:28s} {p.stat().st_size:>8d} bytes")


if __name__ == "__main__":
    main()
