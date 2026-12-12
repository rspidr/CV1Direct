"""Row-ID test patterns for the CV1 dual-panel display path, and an analyser for captured images.

  python rowid.py gen [--out DIR] [--rates 90,100,110,120,130,144] [--frames N]
  python rowid.py analyze CAPTURE.png --meta DIR/pattern_110hz.json [--json report.json]
  python rowid.py sample --meta DIR/pattern_90hz.json --out sample.png [--skip-row 500]
  python rowid.py compare report_90.json report_100.json ...

Pattern (per eye, 1080 px wide; the left eye is x 0-1079, the right eye x 1080-2159):
  x 0, 1079      white edge columns (horizontal calibration / horizontal crop check)
  x 2-13         vertical ladder: 12 px at row%100==0, 8 px at %50, 4 px at %10
  x 16-235       fine code field A: Manchester word (type=0, eye, row), every row unique
  x 244-463      coarse code field: same word with type=1, value=row//16 (constant per 16 rows)
  x 472-631      alternating 1 px white/black rows
  x 640-839      RGB bars (rows 0-599), R/G/B ramps (600-899), eye/rate label and frame counter (900+);
                 1 px white horizontal markers at row%100==0
  x 852-1071     fine code field B (same word as A; a second field measures tilt and confirms findings)
Code word: 13 data bits (type 1, eye 1, value 11) + CRC-11 (poly 0x385) = 24 bits, Manchester.
Field layout in units of h=4 px: white 3h, black 3h (guard; data never has a run >2h), white 1h
(separator), then 24 bits x 2h ('1' = white,black; '0' = black,white). Total 55h = 220 px.
The decoder measures h from the guard, so any horizontal capture scale works.
"""
import argparse, json, os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

EYE_W, H_UNIT, NBITS, CRC_POLY, CRC_BITS = 1080, 4, 24, 0x385, 11
FINE_A, COARSE, FINE_B = 16, 244, 852
LATCH = 222   # panel starts latching rows 222 lines after VSYNC start (measured, CV1)
COARSE_ROWS = 16

# rate: (active rows, front porch, sync, back porch). 90 stock; 100 and 110 = the recipes proven in
# SteamVR (rate.ps1 -FrontPorch 15; 110 with -Rows 1180); 120/130/144 untested reduced-row experiments.
PRESETS = {
    90: (1200, 50, 2, 220),
    100: (1200, 15, 2, 108),
    110: (1180, 15, 2, 7),
    # Match cv1direct/rates.rs: 120 Hz uses 1101 active rows and vTotal 1109.
    120: (1101, 3, 2, 3),
    130: (1011, 3, 2, 3),
    144: (912, 3, 2, 3),
}


def crc(v, nbits):
    reg = 0
    for i in range(nbits - 1, -1, -1):
        reg = ((reg << 1) | ((v >> i) & 1))
        if reg & (1 << CRC_BITS):
            reg ^= CRC_POLY | (1 << CRC_BITS)
    for _ in range(CRC_BITS):
        reg <<= 1
        if reg & (1 << CRC_BITS):
            reg ^= CRC_POLY | (1 << CRC_BITS)
    return reg


def word(typ, eye, value):
    d = (typ << 12) | (eye << 11) | value
    return (d << CRC_BITS) | crc(d, 13)


def unword(w):
    d = w >> CRC_BITS
    if crc(d, 13) != (w & ((1 << CRC_BITS) - 1)):
        return None
    return d >> 12, (d >> 11) & 1, d & 0x7FF


def field_pixels(w):
    """1-D array (55h) of 0/255 for one code field."""
    h = H_UNIT
    px = [255] * (3 * h) + [0] * (3 * h) + [255] * h
    for i in range(NBITS - 1, -1, -1):
        b = (w >> i) & 1
        px += ([255] * h + [0] * h) if b else ([0] * h + [255] * h)
    return np.array(px, np.uint8)


def model(rows, fp, sync, bp, panel_rows=1200):
    """Expected source row shown on each panel row (-1 = blank line). Panel row p latches HDMI line
    (LATCH + p) mod vTotal, counted from VSYNC start; active rows start at line sync+bp."""
    vtotal = rows + fp + sync + bp
    line = (LATCH + np.arange(panel_rows)) % vtotal - (sync + bp)
    return np.where((line >= 0) & (line < rows), line, -1), vtotal


def make_pattern(rows, label, frame=None):
    img = np.zeros((rows, 2 * EYE_W, 3), np.uint8)
    bars = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 255, 255), (255, 0, 255), (255, 255, 0),
            (255, 255, 255), (128, 128, 128)]
    ramp = np.linspace(0, 255, 200).astype(np.uint8)
    for eye in (0, 1):
        o = eye * EYE_W
        e = img[:, o:o + EYE_W]
        e[:, 0] = e[:, EYE_W - 1] = 255
        r = np.arange(rows)
        lad = np.where(r % 100 == 0, 12, np.where(r % 50 == 0, 8, np.where(r % 10 == 0, 4, 0)))
        for y in range(rows):
            e[y, 2:2 + lad[y]] = 255
            fa = field_pixels(word(0, eye, y))[:, None]
            e[y, FINE_A:FINE_A + fa.shape[0]] = fa
            e[y, FINE_B:FINE_B + fa.shape[0]] = fa
            fc = field_pixels(word(1, eye, y // COARSE_ROWS))[:, None]
            e[y, COARSE:COARSE + fc.shape[0]] = fc
        e[0::2, 472:632] = 255
        for i, c in enumerate(bars):
            e[:min(600, rows), 640 + 25 * i:665 + 25 * i] = c
        for k in range(3):
            y0, y1 = 600 + 100 * k, min(700 + 100 * k, rows)
            if y0 < rows:
                e[y0:y1, 640:840, k] = ramp
        e[r % 100 == 0, 640:840] = 255
        if frame is not None:                    # 8-bit frame counter, above the label
            for b in range(8):
                e[rows - 170:rows - 125, 640 + 25 * b:663 + 25 * b] = 255 if (frame >> (7 - b)) & 1 else 40
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im)
    try:
        big, small = ImageFont.truetype("arialbd.ttf", 120), ImageFont.truetype("arial.ttf", 22)
    except OSError:
        big = small = ImageFont.load_default()
    for eye, name in ((0, "L"), (1, "R")):
        x = eye * EYE_W + 690
        d.text((x, rows - 330), name, fill=(255, 255, 255), font=big)
        # label lines must stay inside x 640-839 so they never touch code field B (x >= 852)
        for j, line in enumerate(label.split(" ") + ([f"frame {frame}"] if frame is not None else [])):
            d.text((eye * EYE_W + 645, rows - 110 + 24 * j), line, fill=(200, 200, 200), font=small)
    return im


def cmd_gen(a):
    os.makedirs(a.out, exist_ok=True)
    for hz in [int(x) for x in a.rates.split(",")]:
        rows, fp, sync, bp = PRESETS[hz]
        exp, vtotal = model(rows, fp, sync, bp)
        label = f"{hz}Hz 2160x{rows} vT{vtotal}"
        base = os.path.join(a.out, f"pattern_{hz}hz")
        make_pattern(rows, label).save(base + ".png", optimize=False)
        for f in range(a.frames):
            make_pattern(rows, label, f).save(f"{base}_f{f:03d}.png")
        meta = dict(hz=hz, width=2160, rows=rows, front_porch=fp, sync=sync, back_porch=bp,
                    vtotal=vtotal, blank=vtotal - rows, latch=LATCH,
                    band_panel_row=int(np.argmax(exp < 0)) if (exp < 0).any() else None,
                    rows_never_shown=sorted(set(range(rows)) - set(exp[exp >= 0].tolist()))[:2000],
                    note="Display 1:1 in mode 2160x%d at %d Hz (no scaling)." % (rows, hz))
        json.dump(meta, open(base + ".json", "w"), indent=1)
        print(f"{base}.png  {label}  band at panel row {meta['band_panel_row']}, "
              f"{len(meta['rows_never_shown'])} source rows never shown by the panel model")


# ---------------------------------------------------------------- simulation (sample + self-test)
def panel_view(src, rows, fp, sync, bp):
    """What the 1200-row panel shows for source image src under the scan model (blank rows black)."""
    exp, _ = model(rows, fp, sync, bp)
    out = np.zeros((1200,) + src.shape[1:], np.uint8)
    out[exp >= 0] = src[exp[exp >= 0]]
    return out


def fake_camera(img, sy=3.0, sx=3.0, blur=0.0, tilt=0.0, noise=0.0, crop_top=0, eye=0, barrel=0.0):
    """Simulated photo of one eye: scale, tilt, blur, exposure offset, sensor noise, framing crop."""
    from PIL import ImageFilter
    im = Image.fromarray(img[:, eye * EYE_W:(eye + 1) * EYE_W])
    im = im.resize((int(im.width * sx), int(im.height * sy)), Image.BILINEAR)
    if barrel:   # simulated lens bulge, per colour channel
        arr = np.asarray(im).astype(np.float32)
        im = Image.fromarray(np.stack([undistort(arr[..., c], barrel) for c in range(3)], -1).astype(np.uint8))
    if tilt:
        im = im.rotate(tilt, resample=Image.BILINEAR, expand=True)
    if blur:
        im = im.filter(ImageFilter.GaussianBlur(blur))
    a = np.asarray(im).astype(np.float32) * 0.8 + 20 + np.random.default_rng(1).normal(0, noise, (im.height, im.width, 3))
    return np.clip(a, 0, 255).astype(np.uint8)[crop_top:]


def cmd_sample(a):
    meta = json.load(open(a.meta))
    src = np.asarray(Image.open(a.meta[:-5] + ".png").convert("RGB"))
    pv = panel_view(src, meta["rows"], meta["front_porch"], meta["sync"], meta["back_porch"])
    if a.skip_row is not None:     # fault: the panel row showing that source row shows the next one instead
        p = int(np.where(model(meta["rows"], meta["front_porch"], meta["sync"], meta["back_porch"])[0] == a.skip_row)[0][0])
        pv[p:-1] = pv[p + 1:].copy(); pv[-1] = 0
    Image.fromarray(fake_camera(pv, 2.6, 2.6, blur=0.8, tilt=0.15, noise=4)).save(a.out)
    print(f"{a.out}: simulated photo of the left eye, 2.6 px per panel row, blur, tilt 0.15 deg, noise"
          + (f", source row {a.skip_row} skipped on the panel" if a.skip_row is not None else ""))


def cmd_compare(a):
    print(f"{'rate':>5} {'eye':5} {'px/row':>6} {'rows in view':>13} {'ok':>5} {'unverif':>7}  "
          "unexpected missing | duplicated | reordered")
    for f in a.reports:
        r = json.load(open(f))
        for eye, e in r["eyes"].items():
            fa = e.get("fine_A", {})
            c = e.get("coarse", {})
            pr = fa if fa.get("status") == "ok" else c
            view = "%d-%d" % tuple(pr["panel_rows_in_view"]) if "panel_rows_in_view" in pr else "-"
            print(f"{r['rate']:>5} {eye:5} {pr.get('px_per_panel_row', 0):>6} {view:>13} "
                  f"{fa.get('ok_rows', '-'):>5} {len(fa.get('unverified_capture', [])):>7}  "
                  f"{e['unexpected_missing'] or '-'} | {e['confirmed_duplicated'] or '-'} | "
                  f"{e['confirmed_displaced_or_reordered'] or '-'}" + ("" if e["fine_fields_used"] else "  (coarse only)"))


# ---------------------------------------------------------------- lens straightening
def undistort(gray, k):
    """Radial (barrel) correction about the image centre: output(x) = input(x * (1 + k r^2)).
    Bilinear; pixels outside the input are black. k < 0 undoes barrel bulge, k > 0 undoes pincushion."""
    H, W = gray.shape
    s = max(W, H) / 2.0
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)
    x = (xs - W / 2.0) / s; y = (ys - H / 2.0) / s
    f = 1.0 + k * (x * x + y * y)
    sx = x * f * s + W / 2.0; sy = y * f * s + H / 2.0
    x0 = np.floor(sx).astype(np.int32); y0 = np.floor(sy).astype(np.int32)
    ax = sx - x0; ay = sy - y0

    def at(yy, xx):
        ok = (xx >= 0) & (xx < W) & (yy >= 0) & (yy < H)
        v = np.zeros((H, W), np.float32)
        v[ok] = gray[yy[ok], xx[ok]]
        return v
    return (at(y0, x0) * (1 - ax) * (1 - ay) + at(y0, x0 + 1) * ax * (1 - ay)
            + at(y0 + 1, x0) * (1 - ax) * ay + at(y0 + 1, x0 + 1) * ax * ay)


def best_undistort(gray):
    """Pick the k that lets the most code words decode. Coarse grid, then a fine grid around it.
    Scores on every 8th row only (rows decode independently), so it stays fast."""
    contrast = np.percentile(gray, 99.5) - np.percentile(gray, 0.5)

    def score(k):
        return len(decode_rows(undistort(gray, k)[::8], max(30, 0.35 * contrast)))
    coarse = {round(k, 3): score(k) for k in np.linspace(-0.5, 0.5, 21)}
    k0 = max(coarse, key=coarse.get)
    fine = {round(k, 3): score(k) for k in np.linspace(k0 - 0.05, k0 + 0.05, 11)}
    k1 = max(fine, key=fine.get)
    return k1, fine[k1], coarse[k0]


# ---------------------------------------------------------------- analysis
def decode_rows(gray, min_contrast=30):
    """Per image row: find guards, decode Manchester words. Returns list of (y, x, h, type, eye, value)."""
    out = []
    xg = np.arange(gray.shape[1], dtype=np.float32)
    for y in range(gray.shape[0]):
        p = gray[y]
        lo, hi = np.percentile(p, 2), np.percentile(p, 98)
        if hi - lo < min_contrast:   # dim rows (blank band, blur spill) give no words
            continue
        b = p > (lo + hi) / 2
        edges = np.flatnonzero(np.diff(b.astype(np.int8))) + 1
        starts = np.concatenate(([0], edges)); lens = np.diff(np.concatenate((starts, [len(p)])))
        for i in range(len(starts) - 1):
            if not b[starts[i]] or lens[i] < 5:
                continue
            l1, l2 = lens[i], lens[i + 1]
            if abs(l1 - l2) > 0.3 * max(l1, l2):
                continue
            # the guard gives h to about +-1 px / 6; over 55h that drifts by up to a half-cell, so
            # refine h by maximising the weakest bit's half-cell contrast
            h = (l1 + l2) / 6.0 * (1 + np.linspace(-0.06, 0.06, 13))[:, None, None]
            if starts[i] + 55 * h.min() > len(p):
                continue
            xs = starts[i] + 7 * h
            k = np.arange(NBITS)[None, :, None]
            off = np.array([-0.2, 0, 0.2])[None, None, :] * h
            va = np.interp(xs + (2 * k + 0.5) * h + off, xg, p).mean(2)
            vb = np.interp(xs + (2 * k + 1.5) * h + off, xg, p).mean(2)
            best = np.argmax(np.min(np.abs(va - vb), 1))
            va, vb, h = va[best], vb[best], float(h[best, 0, 0])
            if np.min(np.abs(va - vb)) < 0.12 * (hi - lo):
                continue
            w = int("".join("1" if x else "0" for x in va > vb), 2)
            r = unword(w)
            if r:
                out.append((y, starts[i] + 27.5 * h, h, *r))
    return out


def runs_of(dets):
    """Group detections (sorted by y) into runs of equal value: (value, y_first, y_last, n)."""
    runs = []
    for y, v in dets:
        if runs and runs[-1][0] == v:
            runs[-1][2] = y; runs[-1][3] += 1
        else:
            runs.append([v, y, y, 1])
    return runs


def fit_map(runs, exp_vals, unit):
    """Fit image y = y0 + pitch * panel_row using runs whose value occurs once in the model."""
    pos = {}
    for p, v in enumerate(exp_vals):
        if v >= 0:
            pos.setdefault(v, []).append(p)
    centre = {v: (ps[0] + ps[-1]) / 2.0 for v, ps in pos.items() if ps[-1] - ps[0] < unit + 1}
    pts = [((r[1] + r[2]) / 2.0, centre[r[0]], r[3]) for r in runs if r[0] in centre and r[3] >= 1]
    if len(pts) < 4:
        return None
    # long baselines: neighbouring runs give pitch quantised to whole image rows (2.5 for 2.6);
    # pairs K runs apart are accurate, and a one-row panel shift spoils only K of them
    K = max(1, len(pts) // 20)
    pairs = [(b[0] - a[0]) / (b[1] - a[1]) for a, b in zip(pts, pts[K:]) if 0 < b[1] - a[1] <= 4 * unit * K]
    if not pairs:
        return None
    pitch = float(np.median(pairs))
    y0 = float(np.median([c - pitch * e for c, e, _ in pts]))
    # Refine on the largest consistent group: a panel fault that shifts part of the frame by one row
    # leaves two groups one row apart; fitting both would put the map half a row off everywhere.
    C, E = np.array([(c, e) for c, e, _ in pts]).T
    u = 1 if unit == 1 else unit / 2
    for _ in range(4):
        res = C - (y0 + pitch * E)
        k = np.round(res / (0.5 * pitch * u))
        vals, counts = np.unique(k, return_counts=True)
        sel = np.abs(res - vals[np.argmax(counts)] * 0.5 * pitch * u) < 0.35 * pitch * u
        if sel.sum() < 4:
            break
        pitch, y0 = np.polyfit(E[sel], C[sel], 1)
    return float(pitch), float(y0), pos


def analyse_field(dets, exp_vals, unit, gray_rows_dark, H):
    """Compare one code field's decoded values with the panel-scan model, panel row by panel row.

    Capture artefacts vs panel faults:
      - camera oversampling repeats a value over neighbouring image rows: sampling one image
        window per panel row (from the fitted y = y0 + pitch*row map) removes that;
      - blur/resampling makes some rows undecodable (CRC fails): such a row is 'undecoded', its
        value 'unverified', never 'missing', because the image there is not dark;
      - a panel fault puts the WRONG value (shift, duplicate, reorder) or BLACK at a panel row.
    """
    runs = runs_of(sorted((d[0], d[5]) for d in dets))
    fm = fit_map(runs, exp_vals, unit)
    if not fm:
        return {"status": "no fit (too few decoded rows)"}
    pitch, y0, pos = fm
    if pitch * unit < 2.0:
        return {"status": "insufficient resolution", "px_per_panel_row": round(pitch, 3),
                "need_px_per_unit": 2.0, "unit_rows": unit}
    by_y = {}
    for d in dets:
        by_y.setdefault(d[0], []).append(d[5])
    n = len(exp_vals)
    p_lo = max(0, int(np.ceil((0 - y0) / pitch))); p_hi = min(n - 1, int(np.floor((H - 1 - y0) / pitch)))
    obs = np.full(n, -2)                         # -2 = nothing decoded in this panel row's window
    for p in range(p_lo, p_hi + 1):
        yc = y0 + pitch * p
        vals = [v for y in range(int(np.ceil(yc - 0.35 * pitch)), int(np.floor(yc + 0.35 * pitch)) + 1)
                for v in by_y.get(y, [])] or by_y.get(int(round(yc)), [])
        if vals:
            obs[p] = max(set(vals), key=vals.count)
    res = dict(status="ok", px_per_panel_row=round(pitch, 3), y0=round(y0, 2), panel_rows_in_view=[p_lo, p_hi])
    cnt = dict(ok=0, wrong=0, expected_blank=0, dark_unexpected=0, undecoded=0)
    wrong_ex, dark_ex, undec_vals, shown = [], [], set(), {}
    for p in range(p_lo, p_hi + 1):
        e, o = int(exp_vals[p]), int(obs[p])
        dark = gray_rows_dark[min(max(int(round(y0 + pitch * p)), 0), H - 1)]
        if e < 0 and o >= 0 and o in {int(exp_vals[q]) for q in (p - 1, p + 1) if 0 <= q < n}:
            cnt["expected_blank"] += 1           # blur from the row beside an expected-blank row
            continue
        if o >= 0:
            shown.setdefault(o, []).append(p)
        near = {int(exp_vals[q]) for q in (p - 1, p + 1) if 0 <= q < n} if unit > 1 else set()
        if o == e or (o >= 0 and o in near):     # coarse: band edges may round to the neighbour band
            cnt["ok"] += 1
        elif o >= 0:
            cnt["wrong"] += 1; wrong_ex.append((p, e, o))
        elif e < 0:
            cnt["expected_blank" if dark else "undecoded"] += 1
        elif dark:
            cnt["dark_unexpected"] += 1; dark_ex.append((p, e))
        else:
            cnt["undecoded"] += 1; undec_vals.add(e)

    def offset(v, p):                            # panel rows from p to the nearest expected position of v
        ps = pos.get(v)
        if not ps:
            return 10 ** 6
        d = p - min(ps, key=lambda q: abs(p - q))
        return 0 if abs(d) <= (1 if unit > 1 else 0) else d

    dup, disp = [], []
    for v, ps in shown.items():
        offs = [offset(v, p) for p in ps]
        if 0 in offs and any(o != 0 for o in offs):
            dup.append(v)
        elif 0 not in offs:
            disp.append((v, int(np.median(offs))))
    exp_in_view = {int(exp_vals[p]) for p in range(p_lo, p_hi + 1) if exp_vals[p] >= 0}
    seen = set(shown)
    order = sum(1 for p in range(p_lo + 1, p_hi + 1)
                if obs[p] >= 0 and obs[p - 1] >= 0 and exp_vals[p] == exp_vals[p - 1] + (1 if unit == 1 else 0)
                and obs[p] < obs[p - 1])
    res.update({k + "_rows": v for k, v in cnt.items()})
    res.update(missing_on_panel=sorted(v for v in exp_in_view - seen if v not in undec_vals),
               unverified_capture=sorted(v for v in exp_in_view - seen if v in undec_vals),
               duplicated=sorted(dup), displaced_or_reordered=sorted(v for v, _ in disp),
               displacement=disp_blocks(disp), order_violations=order,
               wrong_examples=wrong_ex[:8], dark_examples=dark_ex[:8])
    return res


def disp_blocks(disp):
    """[(value, offset)] -> ['501-1199 shifted -1 rows', ...]"""
    out = []
    for v, o in sorted(disp):
        if out and v == out[-1][1] + 1 and o == out[-1][2]:
            out[-1][1] = v
        else:
            out.append([v, v, o])
    return [f"{a}{'' if a == b else '-%d' % b} shifted {o:+d} rows" for a, b, o in out]


def blocks(vals):
    vals = sorted(vals); out = []
    for v in vals:
        if out and v == out[-1][1] + 1:
            out[-1][1] = v
        else:
            out.append([v, v])
    return [f"{a}" if a == b else f"{a}-{b}" for a, b in out]


def cmd_analyze(a):
    meta = json.load(open(a.meta))
    exp, vtotal = model(meta["rows"], meta["front_porch"], meta["sync"], meta["back_porch"])
    img = np.asarray(Image.open(a.capture).convert("L"), np.float32)
    k_used = None
    if getattr(a, "undistort", False):
        k_used, words, _ = best_undistort(img)
        img = undistort(img, k_used)
    H = img.shape[0]
    contrast = np.percentile(img, 99.5) - np.percentile(img, 0.5)
    dets = decode_rows(img, max(30, 0.35 * contrast))
    report = {"capture": a.capture, "image_size": [img.shape[1], H], "rate": meta["hz"],
              "vtotal": vtotal, "decoded_words": len(dets), "eyes": {}}
    if k_used is not None:
        report["undistort_k"] = k_used
    for eye, name in ((0, "left"), (1, "right")):
        de = [d for d in dets if d[4] == eye]
        if not de:
            continue
        fine = [d for d in de if d[3] == 0]; coarse = [d for d in de if d[3] == 1]
        xs = [d[1] for d in de]
        x_lo, x_hi = int(max(min(xs) - 200, 0)), int(min(max(xs) + 200, img.shape[1]))
        span = img[:, x_lo:x_hi]
        dark = (np.percentile(span, 98, axis=1) - np.percentile(span, 2, axis=1)) < 0.15 * contrast
        er = {"wrong_eye_words": 0}
        if fine:
            xm = (min(d[1] for d in fine) + max(d[1] for d in fine)) / 2
            for fname, part in (("fine_A", [d for d in fine if d[1] < xm]), ("fine_B", [d for d in fine if d[1] >= xm])):
                if part:
                    er[fname] = analyse_field(part, exp, 1, dark, H)
        if coarse:
            cexp = np.where(exp >= 0, exp // COARSE_ROWS, -1)
            er["coarse"] = analyse_field(coarse, cexp, COARSE_ROWS, dark, H)
        # confirmed = found by every usable fine field (a panel fault shows in both fields A and B;
        # capture artefacts rarely do). No usable fine field: row-level verdicts are withheld.
        good = [er[f] for f in ("fine_A", "fine_B") if er.get(f, {}).get("status") == "ok"]
        er["fine_fields_used"] = len(good)
        never = set(meta.get("rows_never_shown", []))
        er["expected_by_scan_model"] = {"rows_never_shown": blocks(never), "band_panel_row": meta.get("band_panel_row")}
        for k in ("missing_on_panel", "duplicated", "displaced_or_reordered"):
            sets = [set(g[k]) for g in good]
            er["confirmed_" + k] = blocks(set.intersection(*sets)) if sets else []
            er["single_field_" + k] = blocks(set.union(*sets) - set.intersection(*sets)) if len(sets) > 1 else []
        miss = set.intersection(*[set(g["missing_on_panel"]) for g in good]) if good else set()
        er["unexpected_missing"] = blocks(miss - never)
        ref = good[0] if good else er.get("coarse", {})
        if ref.get("status") == "ok":
            lo, hi = ref["panel_rows_in_view"]
            er["framing"] = ("full panel in view" if lo == 0 and hi == 1199 else
                             f"only panel rows {lo}-{hi} captured; rows outside are not judged")
        else:
            er["framing"] = "no usable code field"
        if not good:
            er["note"] = "row-level checks need >= 2 image px per panel row; only coarse (16-row) results apply"
        report["eyes"][name] = er
    s = json.dumps(report, indent=1, default=int)
    if a.json:
        open(a.json, "w").write(s)
    print(s)
    return report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    g = sp.add_parser("gen"); g.add_argument("--out", default="patterns")
    g.add_argument("--rates", default="90,100,110,120,130,144"); g.add_argument("--frames", type=int, default=0)
    z = sp.add_parser("analyze"); z.add_argument("capture"); z.add_argument("--meta", required=True)
    z.add_argument("--json")
    z.add_argument("--undistort", action="store_true", help="search a lens barrel correction first")
    m = sp.add_parser("sample"); m.add_argument("--meta", required=True); m.add_argument("--out", required=True)
    m.add_argument("--skip-row", type=int)
    c = sp.add_parser("compare"); c.add_argument("reports", nargs="+")
    a = ap.parse_args(argv)
    return {"gen": cmd_gen, "analyze": cmd_analyze, "sample": cmd_sample, "compare": cmd_compare}[a.cmd](a)


if __name__ == "__main__":
    main()
