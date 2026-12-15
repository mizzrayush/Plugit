"""Generate multi-resolution Plugit squircle PNG, Windows .ico, and Inno Setup wizard BMPs
matching assets/icons/plugit_app_icon.svg pixel-for-pixel at 4x supersampling.
"""
from __future__ import annotations

import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont


def cubic_bezier(p0, p1, p2, p3, steps: int = 96):
    pts = []
    for i in range(steps + 1):
        t = i / steps
        mt = 1.0 - t
        x = (mt**3) * p0[0] + 3 * (mt**2) * t * p1[0] + 3 * mt * (t**2) * p2[0] + (t**3) * p3[0]
        y = (mt**3) * p0[1] + 3 * (mt**2) * t * p1[1] + 3 * mt * (t**2) * p2[1] + (t**3) * p3[1]
        pts.append((x, y))
    return pts


def squircle_polygon(scale: float):
    s = scale
    pts = []
    pts.append((256 * s, 24 * s))
    pts.append((320 * s, 24 * s))
    pts.extend(cubic_bezier((320 * s, 24 * s), (438 * s, 24 * s), (488 * s, 74 * s), (488 * s, 192 * s))[1:])
    pts.append((488 * s, 320 * s))
    pts.extend(cubic_bezier((488 * s, 320 * s), (488 * s, 438 * s), (438 * s, 488 * s), (320 * s, 488 * s))[1:])
    pts.append((192 * s, 488 * s))
    pts.extend(cubic_bezier((192 * s, 488 * s), (74 * s, 488 * s), (24 * s, 438 * s), (24 * s, 320 * s))[1:])
    pts.append((24 * s, 192 * s))
    pts.extend(cubic_bezier((24 * s, 192 * s), (24 * s, 74 * s), (74 * s, 24 * s), (192 * s, 24 * s))[1:])
    return pts


def lerp_rgb(c0, c1, t: float):
    t = max(0.0, min(1.0, t))
    return tuple(int(round(c0[i] + (c1[i] - c0[i]) * t)) for i in range(len(c0)))


def render_master_icon(size: int = 512, ss: int = 4) -> Image.Image:
    W = size * ss
    scale = W / 512.0
    poly = squircle_polygon(scale)

    # Mask
    mask = Image.new("L", (W, W), 0)
    ImageDraw.Draw(mask).polygon(poly, fill=255)

    # Background vertical gradient: #121B25 (top y=24) -> #0C1219 (52%) -> #060909 (bottom y=488)
    bg = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    px = bg.load()
    y0, y1 = 24.0 * scale, 488.0 * scale
    cx, cy = 256.0 * scale, 150.0 * scale
    glow_r = 240.0 * scale

    c_top = (0x12, 0x1B, 0x25)
    c_mid = (0x0C, 0x12, 0x19)
    c_bot = (0x06, 0x09, 0x09)
    c_cyan = (0x22, 0xD3, 0xEE)

    for y in range(W):
        t = (y - y0) / max(1.0, (y1 - y0))
        t = max(0.0, min(1.0, t))
        base = lerp_rgb(c_top, c_mid, t / 0.52) if t < 0.52 else lerp_rgb(c_mid, c_bot, (t - 0.52) / 0.48)
        dy2 = (y - cy) ** 2
        for x in range(W):
            d = math.sqrt((x - cx) ** 2 + dy2) / glow_r
            g_alpha = 0.0
            if d < 1.0:
                if d < 0.55:
                    g_alpha = 0.16 * (1.0 - (d / 0.55) * 0.68)
                else:
                    g_alpha = 0.05 * (1.0 - (d - 0.55) / 0.45)
            rgb = lerp_rgb(base, c_cyan, g_alpha)
            px[x, y] = (rgb[0], rgb[1], rgb[2], 255)

    # Rim highlight (clipped inside squircle)
    rim_layer = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    rim_draw = ImageDraw.Draw(rim_layer)
    # Build vertical rim gradient strip
    rim_grad = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    rpx = rim_grad.load()
    r0 = (0x22, 0xD3, 0xEE, int(255 * 0.42))
    r1 = (0x29, 0x3B, 0x4F, int(255 * 0.90))
    r2 = (0x1C, 0x29, 0x37, int(255 * 0.70))
    for y in range(W):
        t = max(0.0, min(1.0, (y - y0) / max(1.0, (y1 - y0))))
        col = lerp_rgb(r0, r1, t / 0.35) if t < 0.35 else lerp_rgb(r1, r2, (t - 0.35) / 0.65)
        for x in range(W):
            rpx[x, y] = col
    rim_mask = Image.new("L", (W, W), 0)
    ImageDraw.Draw(rim_mask).line(poly + [poly[0]], fill=255, width=max(4, int(round(3.2 * scale))))
    rim_layer = Image.composite(rim_grad, rim_layer, rim_mask)
    bg.alpha_composite(rim_layer)

    # Apply outer squircle alpha clip
    bg_clipped = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    bg_clipped.paste(bg, (0, 0), mask)

    # Open modular "P" path
    stroke_pts = []
    stroke_pts.append((168 * scale, 368 * scale))
    stroke_pts.append((168 * scale, 156 * scale))
    stroke_pts.extend(cubic_bezier((168 * scale, 156 * scale), (168 * scale, 146 * scale), (174 * scale, 140 * scale), (184 * scale, 140 * scale))[1:])
    stroke_pts.append((266 * scale, 140 * scale))
    stroke_pts.extend(cubic_bezier((266 * scale, 140 * scale), (316 * scale, 140 * scale), (348 * scale, 172 * scale), (348 * scale, 214 * scale))[1:])
    stroke_pts.extend(cubic_bezier((348 * scale, 214 * scale), (348 * scale, 256 * scale), (316 * scale, 286 * scale), (266 * scale, 286 * scale))[1:])
    stroke_pts.append((236 * scale, 286 * scale))

    p_mask = Image.new("L", (W, W), 0)
    p_draw = ImageDraw.Draw(p_mask)
    sw = int(round(36 * scale))
    rad = sw * 0.5
    for i in range(len(stroke_pts) - 1):
        p_draw.line([stroke_pts[i], stroke_pts[i + 1]], fill=255, width=sw)
    for x, y in stroke_pts:
        p_draw.ellipse([x - rad, y - rad, x + rad, y + rad], fill=255)

    p_fill = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    ppx = p_fill.load()
    m0 = (0xE6, 0xED, 0xF3)
    m1 = (0xB0, 0xC0, 0xD2)
    for y in range(int(115 * scale), min(W, int(400 * scale))):
        t = (y - 130 * scale) / max(1.0, (380 * scale - 130 * scale))
        col = lerp_rgb(m0, m1, t)
        for x in range(int(140 * scale), min(W, int(380 * scale))):
            ppx[x, y] = (col[0], col[1], col[2], 255)

    p_layer = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    p_layer.paste(p_fill, (0, 0), p_mask)
    bg_clipped.alpha_composite(p_layer)

    # Cyan core node
    ncx, ncy, nr = 255 * scale, 213 * scale, 28 * scale
    node_mask = Image.new("L", (W, W), 0)
    ImageDraw.Draw(node_mask).ellipse([ncx - nr, ncy - nr, ncx + nr, ncy + nr], fill=255)
    node_fill = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    npx = node_fill.load()
    n0 = (0x67, 0xE8, 0xF9)
    n1 = (0x22, 0xD3, 0xEE)
    n2 = (0x0E, 0xA5, 0xE9)
    for y in range(int(ncy - nr - 2), int(ncy + nr + 2)):
        for x in range(int(ncx - nr - 2), int(ncx + nr + 2)):
            u = ((x - (ncx - nr * 0.7)) * 0.7 + (y - (ncy - nr)) * 0.9) / (2.4 * nr)
            col = lerp_rgb(n0, n1, u / 0.48) if u < 0.48 else lerp_rgb(n1, n2, (u - 0.48) / 0.52)
            npx[x, y] = (col[0], col[1], col[2], 255)
    node_layer = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    node_layer.paste(node_fill, (0, 0), node_mask)
    bg_clipped.alpha_composite(node_layer)

    return bg_clipped.resize((size, size), Image.Resampling.LANCZOS)


def render_wizard_assets(icon_512: Image.Image, out_dir: Path):
    # WizardImageFile: 164 x 314 (dark studio vertical banner with subtle cyan accent strip + Plugit squircle)
    W, H = 164, 314
    banner = Image.new("RGB", (W, H), (0x0C, 0x12, 0x19))
    bpx = banner.load()
    for y in range(H):
        col = lerp_rgb((0x12, 0x1B, 0x25), (0x06, 0x09, 0x09), y / (H - 1))
        for x in range(W):
            bpx[x, y] = col
    draw = ImageDraw.Draw(banner)
    # Clean left cyan hairline bar
    draw.rectangle([0, 0, 2, H], fill=(0x22, 0xD3, 0xEE))
    draw.line([(W - 1, 0), (W - 1, H)], fill=(0x1C, 0x29, 0x37), width=1)
    # Subtle grid dots in studio aesthetic
    for gx in range(20, W - 12, 18):
        for gy in range(20, H - 12, 18):
            draw.point((gx, gy), fill=(0x18, 0x24, 0x32))

    badge = icon_512.resize((88, 88), Image.Resampling.LANCZOS)
    banner.paste(badge, ((W - 88) // 2, 62), badge)

    # Crisp clean typography below icon using bundled font if present
    font_path = Path(__file__).resolve().parent.parent / "assets" / "fonts" / "Roboto-Regular.ttf"
    if font_path.exists():
        f_title = ImageFont.truetype(str(font_path), 16)
        f_sub = ImageFont.truetype(str(font_path), 10)
    else:
        f_title = ImageFont.load_default()
        f_sub = ImageFont.load_default()

    draw.text((W // 2, 168), "PLUGIT STUDIO", fill=(0xE6, 0xED, 0xF3), font=f_title, anchor="mm")
    draw.line([(42, 184), (122, 184)], fill=(0x22, 0xD3, 0xEE), width=2)
    draw.text((W // 2, 202), "Modular Synth &", fill=(0x8B, 0x9B, 0xB0), font=f_sub, anchor="mm")
    draw.text((W // 2, 217), "VST3 / CLAP Forge", fill=(0x8B, 0x9B, 0xB0), font=f_sub, anchor="mm")
    banner.save(out_dir / "plugit_wizard_banner.bmp", format="BMP")

    # WizardSmallImageFile: 55 x 55 (white background required by modern Inno Setup light header or dark studio badge)
    small = Image.new("RGB", (55, 55), (0xFF, 0xFF, 0xFF))
    sm_icon = icon_512.resize((49, 49), Image.Resampling.LANCZOS)
    small.paste(sm_icon, (3, 3), sm_icon)
    small.save(out_dir / "plugit_wizard_small.bmp", format="BMP")


def main():
    root = Path(__file__).resolve().parent.parent
    out_dir = root / "assets" / "icons"
    out_dir.mkdir(parents=True, exist_ok=True)

    icon_512 = render_master_icon(512, ss=4)
    icon_256 = icon_512.resize((256, 256), Image.Resampling.LANCZOS)
    icon_64 = icon_512.resize((64, 64), Image.Resampling.LANCZOS)

    icon_256.save(out_dir / "plugit_app_icon_256.png", format="PNG")
    icon_64.save(out_dir / "plugit_app_icon_64.png", format="PNG")
    icon_512.save(
        out_dir / "plugit_app_icon.ico",
        format="ICO",
        sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
    )
    render_wizard_assets(icon_512, out_dir)
    print(f"Generated icons in: {out_dir}")


if __name__ == "__main__":
    main()
