#!/usr/bin/env python3
"""Generate apps/muse/Muse.ico from the high-resolution master icon artwork.

Applies a 4x supersampled continuous superellipse squircle mask, a subtle top-lit
cyan glass rim, a crisp outer containment hairline for light taskbars, and exports
all standard Windows 10/11 DPI sizes as 32-bit RGBA PNG-compressed ICO frames.
"""

from __future__ import annotations

import argparse
import io
import os
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

ICON_SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)


def make_squircle_mask(size: int, margin_ratio: float = 0.035, power: float = 4.6, ss: int = 4) -> np.ndarray:
    hi = size * ss
    coords = (np.arange(hi, dtype=np.float32) + 0.5) / hi * 2.0 - 1.0
    yy, xx = np.meshgrid(coords, coords, indexing="ij")
    radius = 1.0 - margin_ratio * 2.0
    dist = (np.abs(xx / radius) ** power + np.abs(yy / radius) ** power) ** (1.0 / power)
    edge_px = 1.5 / (hi * radius * 0.5)
    mask_hi = np.clip((1.0 - dist) / edge_px + 0.5, 0.0, 1.0)
    return mask_hi.reshape(size, ss, size, ss).mean(axis=(1, 3)).astype(np.float32)


def render_master_squircle(
    source_path: Path,
    out_size: int = 512,
    zoom: float = 1.06,
    y_shift: float = 0.015,
    margin_ratio: float = 0.035,
) -> Image.Image:
    img = Image.open(source_path).convert("RGBA")
    w, h = img.size
    side = min(w, h)
    crop_side = int(round(side / zoom))
    cx = w / 2.0
    cy = h / 2.0 + y_shift * side
    x0 = max(0, min(w - crop_side, int(round(cx - crop_side / 2.0))))
    y0 = max(0, min(h - crop_side, int(round(cy - crop_side / 2.0))))
    cropped = img.crop((x0, y0, x0 + crop_side, y0 + crop_side)).resize(
        (out_size, out_size), Image.Resampling.LANCZOS
    )
    arr = np.array(cropped, dtype=np.float32) / 255.0

    outer = make_squircle_mask(out_size, margin_ratio=margin_ratio, power=4.6, ss=4)
    rim_outer = make_squircle_mask(out_size, margin_ratio=margin_ratio + 0.0025, power=4.6, ss=4)
    rim_inner = make_squircle_mask(out_size, margin_ratio=margin_ratio + 0.0068, power=4.6, ss=4)
    rim = np.clip(rim_outer - rim_inner, 0.0, 1.0)

    y_grad = np.linspace(1.0, 0.22, out_size, dtype=np.float32)[:, None]
    x_grad = np.linspace(0.95, 0.50, out_size, dtype=np.float32)[None, :]
    rim_weight = (rim * y_grad * x_grad * 0.42)[:, :, None]
    rim_color = np.array([0.48, 0.92, 1.0], dtype=np.float32)
    rgb = np.clip(arr[:, :, :3] * (1.0 - rim_weight) + rim_color * rim_weight, 0.0, 1.0)

    edge_dark = np.clip(outer - rim_outer, 0.0, 1.0)[:, :, None]
    rgb = rgb * (1.0 - edge_dark * 0.35)

    rgba = np.zeros((out_size, out_size, 4), dtype=np.uint8)
    rgba[:, :, :3] = np.round(rgb * 255.0).astype(np.uint8)
    rgba[:, :, 3] = np.round(outer * 255.0).astype(np.uint8)
    return Image.fromarray(rgba, mode="RGBA")


def downsample_icon_frame(master: Image.Image, size: int) -> Image.Image:
    frame = master.resize((size, size), Image.Resampling.LANCZOS)
    if size <= 32:
        r, g, b, a = frame.split()
        rgb = Image.merge("RGB", (r, g, b)).filter(
            ImageFilter.UnsharpMask(radius=0.8, percent=85 if size <= 20 else 55, threshold=2)
        )
        r2, g2, b2 = rgb.split()
        frame = Image.merge("RGBA", (r2, g2, b2, a))
    return frame


def write_png_ico(frames: list[tuple[int, Image.Image]], output_path: Path) -> None:
    encoded: list[tuple[int, bytes]] = []
    for size, img in frames:
        buf = io.BytesIO()
        img.save(buf, format="PNG", optimize=True)
        encoded.append((size, buf.getvalue()))

    count = len(encoded)
    header = struct.pack("<HHH", 0, 1, count)
    offset = 6 + count * 16
    entries = bytearray()
    payload = bytearray()
    for size, png_bytes in encoded:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png_bytes), offset)
        payload += png_bytes
        offset += len(png_bytes)

    output_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = output_path.with_suffix(".ico.tmp")
    with open(tmp_path, "wb") as f:
        f.write(header)
        f.write(entries)
        f.write(payload)
    os.replace(tmp_path, output_path)


def main() -> None:
    repo = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Build muse multi-resolution Windows ICO.")
    parser.add_argument(
        "--source",
        type=Path,
        default=repo / "apps" / "muse" / "assets" / "muse-icon-source.png",
        help="Path to the full-bleed square source artwork.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=repo / "apps" / "muse" / "Muse.ico",
        help="Destination .ico path.",
    )
    args = parser.parse_args()

    master = render_master_squircle(args.source, out_size=512)
    frames = [(size, downsample_icon_frame(master, size)) for size in ICON_SIZES]
    write_png_ico(frames, args.output)
    print(f"Wrote {args.output} ({args.output.stat().st_size} bytes, {len(frames)} frames)")


if __name__ == "__main__":
    main()
