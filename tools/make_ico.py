"""
Convert high-resolution AntDownloadManager master icon artwork into:
  - res/logo_master.png (512x512 RGBA transparent master)
  - res/logo.png        (256x256 RGBA transparent PNG embedded in Win32 resources)
  - res/ant.ico         (Multi-resolution transparent ICO: 16, 24, 32, 48, 64, 128, 256)

Usage:
    python tools/make_ico.py [source_image_path]
"""
import io
import math
import os
import struct
import sys
from collections import deque
from PIL import Image, ImageFilter


def remove_white_bg_and_crop(img: Image.Image) -> Image.Image:
    """Cleanly isolate the dark squircle icon from a white backdrop with anti-aliased edges."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    # Flood-fill from corners to find exterior white/near-white background pixels
    visited = bytearray(w * h)
    q = deque()
    for sx, sy in [(0, 0), (w - 1, 0), (0, h - 1), (w - 1, h - 1)]:
        idx = sy * w + sx
        if not visited[idx]:
            visited[idx] = 1
            q.append((sx, sy))

    def is_bg_like(r, g, b):
        # High luminance and low chroma (white / light gray jpeg fringe)
        mn = min(r, g, b)
        mx = max(r, g, b)
        return mn >= 205 and (mx - mn) <= 35

    bg_mask = bytearray(w * h)
    while q:
        x, y = q.popleft()
        r, g, b, _ = px[x, y]
        if is_bg_like(r, g, b):
            bg_mask[y * w + x] = 1
            for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                if 0 <= nx < w and 0 <= ny < h:
                    nidx = ny * w + nx
                    if not visited[nidx]:
                        visited[nidx] = 1
                        q.append((nx, ny))

    # Find tight bounding box of non-background pixels
    min_x, min_y = w, h
    max_x, max_y = -1, -1
    for y in range(h):
        row_off = y * w
        for x in range(w):
            if not bg_mask[row_off + x]:
                if x < min_x: min_x = x
                if x > max_x: max_x = x
                if y < min_y: min_y = y
                if y > max_y: max_y = y

    if max_x <= min_x or max_y <= min_y:
        raise RuntimeError("Could not detect icon foreground bounds.")

    # Crop tightly to the exact dark squircle interior (inset by 4px on each edge to eliminate
    # any aspect-ratio white sliver or JPEG white halo), then apply a 4x SSAA squircle mask.
    inset_x = 5
    inset_y = 5
    crop_box = (
        min_x + inset_x,
        min_y + inset_y,
        max_x - inset_x + 1,
        max_y - inset_y + 1,
    )
    cropped = rgba.crop(crop_box)

    # Upscale/resize to 512x512 master with high-quality Lanczos
    master_size = 512
    pad = 16
    inner = master_size - pad * 2
    scaled = cropped.resize((inner, inner), Image.Resampling.LANCZOS)

    # Build ultra-smooth 4x supersampled rounded-rectangle alpha mask (r = 22% of inner)
    ss = 4
    mw = inner * ss
    rad = inner * 0.225 * ss
    mask_hi = Image.new("L", (mw, mw), 0)
    mpx = mask_hi.load()
    c0 = rad
    c1 = mw - rad
    r2 = rad * rad
    for y in range(mw):
        dy = 0.0
        if y < c0:
            dy = c0 - (y + 0.5)
        elif y >= c1:
            dy = (y + 0.5) - c1
        dy2 = dy * dy
        for x in range(mw):
            if dy == 0.0:
                mpx[x, y] = 255
            else:
                dx = 0.0
                if x < c0:
                    dx = c0 - (x + 0.5)
                elif x >= c1:
                    dx = (x + 0.5) - c1
                if dx == 0.0 or (dx * dx + dy2 <= r2):
                    mpx[x, y] = 255

    alpha_mask = mask_hi.resize((inner, inner), Image.Resampling.BOX)

    # Also zero out any remaining high-luminance white corner bleed near outer perimeter
    spx = scaled.load()
    ampx = alpha_mask.load()
    for y in range(inner):
        for x in range(inner):
            a = ampx[x, y]
            r, g, b, _ = spx[x, y]
            if a > 0 and min(r, g, b) > 160 and (max(r, g, b) - min(r, g, b)) < 35:
                # Only strip neutral white/light-gray pixels near the corners
                dist_edge = min(x, y, inner - 1 - x, inner - 1 - y)
                if dist_edge < 32:
                    a = 0
            spx[x, y] = (r, g, b, a)

    canvas = Image.new("RGBA", (master_size, master_size), (0, 0, 0, 0))
    canvas.paste(scaled, (pad, pad), scaled)
    return canvas


def render_size(master: Image.Image, size: int) -> Image.Image:
    """High-quality resize with subtle crispness boost for small icon sizes."""
    if size == master.width:
        return master.copy()
    # Step down gradually for very small sizes to preserve bold ant & arrow detail
    img = master
    while img.width >= size * 3:
        img = img.resize((img.width // 2, img.height // 2), Image.Resampling.LANCZOS)
    img = img.resize((size, size), Image.Resampling.LANCZOS)
    if size <= 48:
        # Gentle unsharp mask on RGB only (keep smooth alpha intact)
        r, g, b, a = img.split()
        rgb = Image.merge("RGB", (r, g, b))
        pct = 55 if size <= 24 else 35
        rgb = rgb.filter(ImageFilter.UnsharpMask(radius=0.8, percent=pct, threshold=3))
        r2, g2, b2 = rgb.split()
        img = Image.merge("RGBA", (r2, g2, b2, a))
    return img


def encode_bmp_ico_entry(im: Image.Image) -> bytes:
    """Encode 32-bit BGRA DIB (XOR + AND mask) for classic Win32 ICO compatibility (<= 128px)."""
    w, h = im.size
    rgba = im.convert("RGBA")
    px = rgba.load()

    xor_buf = bytearray(w * h * 4)
    and_stride = ((w + 31) // 32) * 4
    and_buf = bytearray(and_stride * h)

    # ICO DIBs are stored bottom-up
    for row in range(h):
        src_y = h - 1 - row
        xor_row = row * w * 4
        and_row = row * and_stride
        for x in range(w):
            r, g, b, a = px[x, src_y]
            off = xor_row + x * 4
            xor_buf[off + 0] = b
            xor_buf[off + 1] = g
            xor_buf[off + 2] = r
            xor_buf[off + 3] = a
            if a < 16:
                and_buf[and_row + (x >> 3)] |= (0x80 >> (x & 7))

    header = struct.pack(
        "<IIIHHIIIIII",
        40,              # biSize
        w,               # biWidth
        h * 2,           # biHeight (XOR + AND)
        1,               # biPlanes
        32,              # biBitCount
        0,               # biCompression (BI_RGB)
        len(xor_buf),    # biSizeImage
        0, 0, 0, 0
    )
    return header + bytes(xor_buf) + bytes(and_buf)


def encode_png_ico_entry(im: Image.Image) -> bytes:
    """Encode PNG-compressed ICO frame (standard Vista+ format for 256x256)."""
    bio = io.BytesIO()
    im.save(bio, format="PNG", optimize=True)
    return bio.getvalue()


def write_ico(master: Image.Image, out_path: str, sizes=(16, 24, 32, 48, 64, 128, 256)):
    entries = []
    for sz in sizes:
        im = render_size(master, sz)
        # Use PNG payload for 256x256 (standard Windows Vista+ ICO), raw 32-bit DIB for <=128px
        payload = encode_png_ico_entry(im) if sz >= 256 else encode_bmp_ico_entry(im)
        entries.append((sz, payload))

    count = len(entries)
    offset = 6 + 16 * count
    with open(out_path, "wb") as f:
        f.write(struct.pack("<HHH", 0, 1, count))
        for sz, payload in entries:
            dim = 0 if sz >= 256 else sz
            f.write(struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(payload), offset))
            offset += len(payload)
        for _, payload in entries:
            f.write(payload)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    res_dir = os.path.join(root, "res")
    master_png = os.path.join(res_dir, "logo_master.png")
    logo_png = os.path.join(res_dir, "logo.png")
    ico_path = os.path.join(res_dir, "ant.ico")

    if len(sys.argv) >= 2 and os.path.exists(sys.argv[1]):
        src = Image.open(sys.argv[1])
        master = remove_white_bg_and_crop(src)
        master.save(master_png, format="PNG", optimize=True)
        print(f"Saved transparent master: {master_png} ({master.size})")
    elif os.path.exists(master_png):
        master = Image.open(master_png).convert("RGBA")
        print(f"Loaded existing master: {master_png} ({master.size})")
    else:
        print("Error: Provide source image path or place res/logo_master.png", file=sys.stderr)
        sys.exit(1)

    logo256 = render_size(master, 256)
    logo256.save(logo_png, format="PNG", optimize=True)
    print(f"Saved embedded logo: {logo_png} ({os.path.getsize(logo_png)} bytes)")

    write_ico(master, ico_path)
    print(f"Saved multi-res ICO: {ico_path} ({os.path.getsize(ico_path)} bytes)")


if __name__ == "__main__":
    main()
