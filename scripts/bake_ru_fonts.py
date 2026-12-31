#!/usr/bin/env python3
"""
Bake Pusab-Rus.ttf (or any TTF) into two GD-authentic BMFont atlases (SD / HD / UHD):
  - bmi-ru-big  : crisp white fill + thick black outline + subtle drop shadow (like bigFont.fnt)
  - bmi-ru-gold : yellow->gold->orange vertical gradient + thick black outline + drop shadow (like goldFont.fnt)

Zero external Python dependencies (stdlib only: zlib, struct, re, math, json).
Uses Geode CLI to rasterize clean anti-aliased glyphs from the TTF, then applies
an exact 2-pass Euclidean Distance Transform outline + gradient + shelf repack,
and automatically aliases missing lowercase/yo glyphs to uppercase (matching GD Pusab).
"""
import json
import math
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "resources" / "fonts" / "baked"

CHARSET_STR = (
    " !\"#$%&'()*+,-./0123456789:;<=>?@"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`"
    "abcdefghijklmnopqrstuvwxyz{|}~"
    "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"
    "абвгдеёжзийклмнопрстуфхцчшщъыьэюя"
    "№«»—–°±"
)


def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png_rgba(data: bytes):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("Invalid PNG signature")
    pos = 8
    w = h = bit_depth = color_type = 0
    idat_chunks = []
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if ctype == b"IHDR":
            w, h, bit_depth, color_type, _comp, _filt, interlace = struct.unpack(">IIBBBBB", chunk)
            if bit_depth != 8 or interlace != 0:
                raise ValueError(f"Unsupported PNG: bit_depth={bit_depth}, interlace={interlace}")
        elif ctype == b"IDAT":
            idat_chunks.append(chunk)
        elif ctype == b"IEND":
            break

    raw = zlib.decompress(b"".join(idat_chunks))
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[color_type]
    stride = w * bpp
    recon = bytearray(h * stride)
    prev = bytearray(stride)
    idx = 0
    for y in range(h):
        ftype = raw[idx]
        idx += 1
        row = bytearray(raw[idx:idx + stride])
        idx += stride
        if ftype == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + _paeth(a, b, c)) & 0xFF
        elif ftype != 0:
            raise ValueError(f"Unsupported PNG filter {ftype}")
        recon[y * stride:(y + 1) * stride] = row
        prev = row

    if color_type == 6:
        return w, h, recon
    rgba = bytearray(w * h * 4)
    if color_type == 4:
        for i in range(w * h):
            g, a = recon[i * 2], recon[i * 2 + 1]
            o = i * 4
            rgba[o] = rgba[o + 1] = rgba[o + 2] = g
            rgba[o + 3] = a
    elif color_type == 2:
        for i in range(w * h):
            o = i * 4
            rgba[o:o + 3] = recon[i * 3:i * 3 + 3]
            rgba[o + 3] = 255
    elif color_type == 0:
        for i in range(w * h):
            g = recon[i]
            o = i * 4
            rgba[o] = rgba[o + 1] = rgba[o + 2] = g
            rgba[o + 3] = 255
    return w, h, rgba


def write_png_rgba(w: int, h: int, rgba: bytearray) -> bytes:
    def chunk(ctype: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(ctype + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    stride = w * 4
    rows = bytearray((stride + 1) * h)
    for y in range(h):
        dst = y * (stride + 1)
        rows[dst] = 0
        rows[dst + 1:dst + 1 + stride] = rgba[y * stride:(y + 1) * stride]
    idat = zlib.compress(bytes(rows), 7)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def _edt_1d(f, n: int):
    inf = 1e20
    v = [0] * n
    z = [0.0] * (n + 1)
    k = 0
    v[0] = 0
    z[0] = -inf
    z[1] = inf
    for q in range(1, n):
        fq = f[q]
        while True:
            vk = v[k]
            s = ((fq + q * q) - (f[vk] + vk * vk)) / (2.0 * (q - vk))
            if s <= z[k]:
                k -= 1
            else:
                break
        k += 1
        v[k] = q
        z[k] = s
        z[k + 1] = inf
    out = [0.0] * n
    k = 0
    for q in range(n):
        while z[k + 1] < q:
            k += 1
        dq = q - v[k]
        out[q] = dq * dq + f[v[k]]
    return out


def compute_glyph_variants(alpha_grid, gw: int, gh: int, yoffset: float,
                           grad_top: float, grad_bot: float,
                           radius_big: float, radius_gold: float,
                           shadow_dx: int, shadow_dy: int):
    """Returns (ow, oh, pad_l, pad_t, rgba_big, rgba_gold) sharing one EDT pass."""
    max_r = max(radius_big, radius_gold)
    pad_l = int(math.ceil(max_r)) + 1
    pad_t = int(math.ceil(max_r)) + 1
    pad_r = int(math.ceil(max_r)) + 1 + max(0, shadow_dx)
    pad_b = int(math.ceil(max_r)) + 1 + max(0, shadow_dy)
    ow = gw + pad_l + pad_r
    oh = gh + pad_t + pad_b

    a_pad = [0] * (ow * oh)
    for y in range(gh):
        src_off = y * gw
        dst_off = (y + pad_t) * ow + pad_l
        a_pad[dst_off:dst_off + gw] = alpha_grid[src_off:src_off + gw]

    inf = 1e12
    col_d = [0.0] * (ow * oh)
    for x in range(ow):
        f = [0.0 if a_pad[y * ow + x] >= 120 else inf for y in range(oh)]
        d = _edt_1d(f, oh)
        for y in range(oh):
            col_d[y * ow + x] = d[y]

    dist_sq = [0.0] * (ow * oh)
    for y in range(oh):
        off = y * ow
        dist_sq[off:off + ow] = _edt_1d(col_d[off:off + ow], ow)

    def make_ring(rad: float):
        arr = [0.0] * (ow * oh)
        ro = rad + 0.50
        ri = max(0.0, rad - 0.50)
        ro_sq = ro * ro
        inv_f = 1.0 / max(1e-4, ro - ri)
        for i in range(ow * oh):
            dsq = dist_sq[i]
            if dsq <= 0.0:
                oa = 1.0
            elif dsq < ro_sq:
                dist = math.sqrt(dsq)
                oa = 1.0 if dist <= ri else max(0.0, min(1.0, (ro - dist) * inv_f))
            else:
                oa = 0.0
            ga = a_pad[i] / 255.0
            arr[i] = ga if ga > oa else oa
        return arr

    out_big  = make_ring(radius_big)
    out_gold = make_ring(radius_gold)

    rgba_big = bytearray(ow * oh * 4)
    rgba_gold = bytearray(ow * oh * 4)
    grad_span = max(1.0, grad_bot - grad_top)

    for y in range(oh):
        line_y = yoffset + (y - pad_t)
        t = max(0.0, min(1.0, (line_y - grad_top) / grad_span))
        if t < 0.42:
            u = t / 0.42
            gr = 255.0
            gg = 250.0 + (208.0 - 250.0) * u
            gb = 104.0 + (24.0 - 104.0) * u
        else:
            u = (t - 0.42) / 0.58
            gr = 255.0 + (242.0 - 255.0) * u
            gg = 208.0 + (122.0 - 208.0) * u
            gb = 24.0 + (4.0 - 24.0) * u

        row_off = y * ow
        for x in range(ow):
            idx = row_off + x
            fa = a_pad[idx] / 255.0
            o = idx * 4

            # Crisp white bigFont with light bottom shadow
            sh_b = 0.0
            if (shadow_dx or shadow_dy) and x >= shadow_dx and y >= shadow_dy:
                sh_b = out_big[(y - shadow_dy) * ow + (x - shadow_dx)] * 0.30
            ob = out_big[idx]
            dark_b = ob + sh_b * (1.0 - ob)
            tot_b = fa + dark_b * (1.0 - fa)
            if tot_b > 1e-4:
                wb = min(255, max(0, int(round((255.0 * fa) / tot_b))))
                rgba_big[o] = wb
                rgba_big[o + 1] = wb
                rgba_big[o + 2] = wb
                rgba_big[o + 3] = min(255, max(0, int(round(tot_b * 255.0))))

            # Rich goldFont with classic GD outline & shadow
            sh_g = 0.0
            if (shadow_dx or shadow_dy) and x >= shadow_dx and y >= shadow_dy:
                sh_g = out_gold[(y - shadow_dy) * ow + (x - shadow_dx)] * 0.42
            og = out_gold[idx]
            dark_g = og + sh_g * (1.0 - og)
            tot_g = fa + dark_g * (1.0 - fa)
            if tot_g > 1e-4:
                inv_g = 1.0 / tot_g
                rgba_gold[o] = min(255, max(0, int(round((gr * fa) * inv_g))))
                rgba_gold[o + 1] = min(255, max(0, int(round((gg * fa) * inv_g))))
                rgba_gold[o + 2] = min(255, max(0, int(round((gb * fa) * inv_g))))
                rgba_gold[o + 3] = min(255, max(0, int(round(tot_g * 255.0))))

    return ow, oh, pad_l, pad_t, rgba_big, rgba_gold


def parse_fnt(text: str):
    info_line = ""
    common = {}
    chars = []
    kernings = []
    kv_re = re.compile(r'(\w+)=("[^"]*"|\S+)')

    for line in text.splitlines():
        s = line.strip()
        if not s:
            continue
        if s.startswith("info "):
            info_line = s
        elif s.startswith("common "):
            for k, v in kv_re.findall(s):
                common[k] = float(v) if "." in v else int(v)
        elif s.startswith("char "):
            d = {}
            for k, v in kv_re.findall(s):
                d[k] = float(v) if "." in v else int(v)
            if "id" in d:
                chars.append(d)
        elif s.startswith("kerning "):
            kernings.append(s)
    return info_line, common, chars, kernings


def pack_rects(rects, margin: int = 2):
    """Simple shelf-packer returning (atlas_w, atlas_h, placements)."""
    if not rects:
        return 64, 64, {}
    total_area = sum((w + margin) * (h + margin) for _, w, h in rects)
    max_w = max(w + margin * 2 for _, w, _ in rects)
    target_w = max(max_w, int(math.sqrt(total_area * 1.25)))
    # Round up to next multiple of 64 (or power-of-two-friendly width)
    atlas_w = ((target_w + 63) // 64) * 64

    ordered = sorted(rects, key=lambda r: (-r[2], -r[1]))
    placements = {}
    cur_x = margin
    cur_y = margin
    shelf_h = 0
    for cid, w, h in ordered:
        if cur_x + w + margin > atlas_w:
            cur_x = margin
            cur_y += shelf_h + margin
            shelf_h = 0
        placements[cid] = (cur_x, cur_y)
        cur_x += w + margin
        if h > shelf_h:
            shelf_h = h
    atlas_h = cur_y + shelf_h + margin
    atlas_h = ((atlas_h + 15) // 16) * 16
    return atlas_w, atlas_h, placements


def bake_scale(fnt_path: pathlib.Path, png_path: pathlib.Path, suffix: str, scale_mul: float):
    info_line, common, chars, kernings = parse_fnt(fnt_path.read_text(encoding="utf-8"))
    src_w, src_h, src_rgba = read_png_rgba(png_path.read_bytes())

    # Crisp vanilla-matched GD Pusab outline thickness across SD (1x), HD (2x), UHD (4x)
    radius_big  = 1.25 * scale_mul
    radius_gold = 1.45 * scale_mul
    shadow_dx   = max(0, int(round(0.45 * scale_mul)))
    shadow_dy   = max(1, int(round(0.80 * scale_mul)))
    extra_adv   = radius_big * 0.45

    # Estimate global cap-height top/bottom for seamless gold vertical gradient across a line
    cap_tops = []
    cap_bots = []
    for c in chars:
        cid = int(c["id"])
        ch = chr(cid)
        if (("A" <= ch <= "Z") or ("А" <= ch <= "Я")) and int(c.get("width", 0)) > 0 and int(c.get("height", 0)) > 0:
            yo = float(c.get("yoffset", 0.0))
            hh = float(c["height"])
            cap_tops.append(yo)
            cap_bots.append(yo + hh)

    if cap_tops:
        cap_tops.sort()
        cap_bots.sort()
        grad_top = cap_tops[len(cap_tops) // 4]
        grad_bot = cap_bots[(len(cap_bots) * 3) // 4]
    else:
        grad_top = 0.0
        grad_bot = float(common.get("base", 24.0))

    rendered = {}  # cid -> (ow, oh, pad_l, pad_t, rgba_big, rgba_gold, orig_dict)
    zero_chars = {}

    for c in chars:
        cid = int(c["id"])
        gw = int(c.get("width", 0))
        gh = int(c.get("height", 0))
        gx = int(c.get("x", 0))
        gy = int(c.get("y", 0))
        if gw <= 0 or gh <= 0 or gx < 0 or gy < 0 or gx + gw > src_w or gy + gh > src_h:
            zero_chars[cid] = c
            continue

        alpha = [0] * (gw * gh)
        has_ink = False
        for y in range(gh):
            srow = ((gy + y) * src_w + gx) * 4
            drow = y * gw
            for x in range(gw):
                a = src_rgba[srow + x * 4 + 3]
                alpha[drow + x] = a
                if a >= 32:
                    has_ink = True
        if not has_ink:
            zero_chars[cid] = c
            continue

        yo = float(c.get("yoffset", 0.0))
        ow, oh, pl, pt, r_big, r_gold = compute_glyph_variants(
            alpha, gw, gh, yo, grad_top, grad_bot, radius_big, radius_gold, shadow_dx, shadow_dy
        )
        rendered[cid] = (ow, oh, pl, pt, r_big, r_gold, c)

    rects = [(cid, v[0], v[1]) for cid, v in rendered.items()]
    atlas_w, atlas_h, placements = pack_rects(rects, margin=max(2, int(round(scale_mul))))

    atlas_big = bytearray(atlas_w * atlas_h * 4)
    atlas_gold = bytearray(atlas_w * atlas_h * 4)
    final_chars = {}

    for cid, (ow, oh, pl, pt, r_big, r_gold, orig) in rendered.items():
        px, py = placements[cid]
        for y in range(oh):
            src_off = y * ow * 4
            dst_off = ((py + y) * atlas_w + px) * 4
            atlas_big[dst_off:dst_off + ow * 4] = r_big[src_off:src_off + ow * 4]
            atlas_gold[dst_off:dst_off + ow * 4] = r_gold[src_off:src_off + ow * 4]
        final_chars[cid] = {
            "id": cid,
            "x": px,
            "y": py,
            "width": ow,
            "height": oh,
            "xoffset": float(orig.get("xoffset", 0.0)) - pl,
            "yoffset": float(orig.get("yoffset", 0.0)) - pt,
            "xadvance": float(orig.get("xadvance", ow)) + extra_adv,
        }

    for cid, orig in zero_chars.items():
        final_chars[cid] = {
            "id": cid,
            "x": 0,
            "y": 0,
            "width": 0,
            "height": 0,
            "xoffset": float(orig.get("xoffset", 0.0)),
            "yoffset": float(orig.get("yoffset", 0.0)),
            "xadvance": float(orig.get("xadvance", 0.0)),
        }

    # Safeguard for all-caps Pusab ports: alias missing lowercase letters to uppercase (and Yo -> E)
    aliases = []
    for lo, hi in list(zip("abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ")) + \
                  list(zip("абвгдеёжзийклмнопрстуфхцчшщъыьэюя", "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ")):
        aliases.append((ord(lo), ord(hi)))
    aliases.append((ord("Ё"), ord("Е")))
    aliases.append((ord("ё"), ord("е")))
    aliases.append((ord("ё"), ord("Е")))

    aliased_cnt = 0
    for dst_id, src_id in aliases:
        dst_entry = final_chars.get(dst_id)
        src_entry = final_chars.get(src_id)
        if (dst_entry is None or dst_entry["width"] == 0) and src_entry is not None and src_entry["width"] > 0:
            cp = dict(src_entry)
            cp["id"] = dst_id
            final_chars[dst_id] = cp
            aliased_cnt += 1

    def write_variant(prefix: str, atlas_rgba: bytearray):
        png_name = f"{prefix}{suffix}.png"
        fnt_name = f"{prefix}{suffix}.fnt"
        (OUT_DIR / png_name).write_bytes(write_png_rgba(atlas_w, atlas_h, atlas_rgba))

        lh = common.get("lineHeight", 28)
        base = common.get("base", 22)
        sorted_ids = sorted(final_chars.keys())
        lines = [
            info_line or f'info face="Pusab-Rus.ttf" size={int(round(24 * scale_mul))} bold=0 italic=0 charset="" unicode=1 stretchH=100 smooth=1 aa=1 padding=0,0,0,0 spacing=1,1',
            f"common lineHeight={lh} base={base} scaleW={atlas_w} scaleH={atlas_h} pages=1 packed=0",
            f'page id=0 file="{png_name}"',
            f"chars count={len(sorted_ids)}",
        ]
        for cid in sorted_ids:
            c = final_chars[cid]
            lines.append(
                f"char id={cid} x={c['x']} y={c['y']} width={c['width']} height={c['height']} "
                f"xoffset={c['xoffset']:.3f} yoffset={c['yoffset']:.3f} xadvance={c['xadvance']:.3f} page=0 chnl=0"
            )
        if kernings:
            lines.append(f"kernings count={len(kernings)}")
            lines.extend(kernings)
        (OUT_DIR / fnt_name).write_text("\n".join(lines) + "\n", encoding="utf-8")

    write_variant("bmi-ru-big", atlas_big)
    write_variant("bmi-ru-gold", atlas_gold)
    print(f"  baked {suffix or 'sd':4s}: {len(rendered)} glyphs ({aliased_cnt} aliased), atlas {atlas_w}x{atlas_h}")


def rasterize_ttf_with_geode(ttf_path: pathlib.Path, tmp_in: pathlib.Path, tmp_out: pathlib.Path):
    shutil.copy2(ttf_path, tmp_in / ttf_path.name)
    tmp_mod = {
        "geode": "6.2.0",
        "gd": {"android64": "2.2091"},
        "id": "evga314.better_mobile_input",
        "name": "Better Mobile Input",
        "version": "v0.3.0-beta.3",
        "developer": "Evga314",
        "description": "Temp font bake",
        "resources": {
            "fonts": {
                "bmi-ru-header": {
                    "path": ttf_path.name,
                    "size": 96,
                    "charset": "32-126,1025,1105,1040-1103",
                }
            }
        },
    }
    (tmp_in / "mod.json").write_text(json.dumps(tmp_mod, indent=2, ensure_ascii=False), encoding="utf-8")
    geode_bin = shutil.which("geode") or str(pathlib.Path.home() / ".cargo/bin/geode")
    cmd = [geode_bin, "package", "resources", str(tmp_in), str(tmp_out)]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode == 0 and list(tmp_out.rglob("bmi-ru-header*.fnt")):
        return
    raise RuntimeError(f"Geode CLI failed (rc={res.returncode}):\ncmd={cmd}\nstdout={res.stdout}\nstderr={res.stderr}")

def main():
    ttf_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else (ROOT / "resources/fonts/Pusab-Rus.ttf")
    if not ttf_path.exists():
        print(f"ERROR: Font file not found: {ttf_path}", file=sys.stderr)
        sys.exit(1)

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    print(f"Baking GD outlined + gold BMFonts from: {ttf_path.name}")

    with tempfile.TemporaryDirectory() as td:
        tmp_in = pathlib.Path(td) / "in"
        tmp_out = pathlib.Path(td) / "out"
        tmp_in.mkdir()
        tmp_out.mkdir()

        rasterize_ttf_with_geode(ttf_path, tmp_in, tmp_out)

        scale_specs = [
            ("",     1.0),
            ("-hd",  2.0),
            ("-uhd", 4.0),
        ]
        found_any = False
        for suffix, mul in scale_specs:
            fnts = list(tmp_out.rglob(f"bmi-ru-header{suffix}.fnt"))
            pngs = list(tmp_out.rglob(f"bmi-ru-header{suffix}.png"))
            if fnts and pngs:
                bake_scale(fnts[0], pngs[0], suffix, mul)
                found_any = True

        if not found_any:
            raise RuntimeError(f"No bmi-ru-header*.fnt/.png generated in {tmp_out}")

    print(f"OK: Baked 12 files (bmi-ru-big & bmi-ru-gold SD/HD/UHD) into {OUT_DIR}")


if __name__ == "__main__":
    main()
