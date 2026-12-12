"""Self-test: simulated panel faults must be found; camera artefacts must not be reported as faults.

  python test_rowid.py
Panel image = source pattern mapped through the scan model, then a fault is applied, then a
simulated camera (scale, blur, tilt, noise, framing) captures it.
"""
import json, os, sys, tempfile
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # works under python -I too
import rowid

TMP = tempfile.mkdtemp()


def panel(hz):
    rows, fp, sync, bp = rowid.PRESETS[hz]
    exp, _ = rowid.model(rows, fp, sync, bp)
    meta = os.path.join(TMP, f"m{hz}.json")
    json.dump(dict(hz=hz, rows=rows, front_porch=fp, sync=sync, back_porch=bp,
                   rows_never_shown=sorted(set(range(rows)) - set(exp[exp >= 0].tolist())),
                   band_panel_row=None), open(meta, "w"))
    return rowid.panel_view(np.asarray(rowid.make_pattern(rows, f"{hz}")), rows, fp, sync, bp), meta


def camera(img, *args, **kw):
    p = os.path.join(TMP, "cap.png"); Image.fromarray(rowid.fake_camera(img, *args, **kw)).save(p)
    return p


def run(cap, meta, eye="left", undistort=False):
    class A: pass
    a = A(); a.capture, a.meta, a.json, a.undistort = cap, meta, None, undistort
    import io, contextlib
    with contextlib.redirect_stdout(io.StringIO()):
        return rowid.cmd_analyze(a)["eyes"][eye]


def check(name, cond, info=""):
    print(f"[{'PASS' if cond else 'FAIL'}] {name} {info}")
    return cond


ok = True
assert rowid.unword(rowid.word(0, 1, 1199)) == (0, 1, 1199)
assert rowid.unword(rowid.word(0, 1, 1199) ^ 1) is None
for rows, fr in ((1200, None), (912, 255)):                  # labels/markers never overwrite a code field
    a = np.asarray(rowid.make_pattern(rows, "144Hz 2160x912 vT920", fr))[:, :, 0]
    for eye in (0, 1):
        for x0, typ in ((rowid.FINE_A, 0), (rowid.COARSE, 1), (rowid.FINE_B, 0)):
            for y in range(rows):
                want = rowid.field_pixels(rowid.word(typ, eye, y // (rowid.COARSE_ROWS if typ else 1)))
                assert (a[y, eye * 1080 + x0:eye * 1080 + x0 + 220] == want).all(), (rows, eye, x0, y)
ok &= check("every code row intact in generated patterns", True)

p90, m90 = panel(90)
r = run(camera(p90, 3.0, 3.0, blur=1.0, tilt=0.15, noise=4), m90)
ok &= check("clean 3x capture + blur/tilt/noise: no faults",
            not r["confirmed_missing_on_panel"] and not r["confirmed_duplicated"]
            and not r["confirmed_displaced_or_reordered"] and r["fine_A"]["ok_rows"] > 1150,
            f"ok={r['fine_A']['ok_rows']} undecoded={r['fine_A']['undecoded_rows']}")

r = run(camera(p90, 2.37, 2.6, blur=0.8, noise=6), m90)
ok &= check("non-integer scale 2.37 + noise: no faults, artefacts at most 'unverified'",
            r["fine_fields_used"] == 2 and not r["confirmed_missing_on_panel"]
            and not r["confirmed_displaced_or_reordered"] and not r["confirmed_duplicated"],
            f"ok={r['fine_A'].get('ok_rows')} unverified={len(r['fine_A'].get('unverified_capture', []))}")

r = run(camera(p90, 2.37, 2.6, blur=1.6, noise=6), m90)       # out of focus at the resolution limit
r = run(camera(p90, 2.6, 2.6, blur=0.8, barrel=0.25), m90, undistort=True)
ok &= check("barrel-bent photo + --undistort: rows judged, no faults",
            r["fine_fields_used"] == 2 and not r["confirmed_missing_on_panel"]
            and not r["confirmed_duplicated"] and not r["confirmed_displaced_or_reordered"],
            f"k={r.get('undistort_k')} fine fields used={r['fine_fields_used']} ok={r['fine_A'].get('ok_rows')}")

ok &= check("heavy blur at 2.37 px/row: row verdicts withheld, never 'missing'",
            not r["confirmed_missing_on_panel"] and not r["unexpected_missing"],
            f"fine fields used={r['fine_fields_used']} note={r.get('note', '-')}")

f = p90.copy(); f[500:-1] = p90[501:]; f[-1] = 0          # panel skips source row 500
r = run(camera(f, 3.0, 3.0, blur=0.8), m90)
ok &= check("skipped row 500 -> missing 500, rows after shifted",
            r["confirmed_missing_on_panel"] == ["500"], f"{r['confirmed_missing_on_panel']} {r['fine_A']['displacement'][:2]}")

f = p90.copy(); f[300], f[301] = p90[301], p90[300]          # two rows swapped
r = run(camera(f, 3.0, 3.0, blur=0.8), m90)
ok &= check("swapped rows 300/301 -> reordered", r["confirmed_displaced_or_reordered"] == ["300-301"],
            f"{r['confirmed_displaced_or_reordered']} order_violations={r['fine_A']['order_violations']}")

f = p90.copy(); f[700:711] = p90[100:111]                    # rows 100-110 repeated at 700
r = run(camera(f, 3.0, 3.0, blur=0.8), m90)
ok &= check("rows 100-110 repeated at 700 -> duplicated, 700-710 missing",
            r["confirmed_duplicated"] == ["100-110"] and r["confirmed_missing_on_panel"] == ["700-710"],
            f"dup={r['confirmed_duplicated']} miss={r['confirmed_missing_on_panel']}")

f = p90.copy(); f[:40] = 0                                   # panel top 40 rows black
r = run(camera(f, 3.0, 3.0, blur=0.8), m90)
ok &= check("panel top 40 rows black -> missing 0-39 (dark)", r["confirmed_missing_on_panel"] == ["0-39"],
            f"{r['confirmed_missing_on_panel']} dark={r['fine_A']['dark_unexpected_rows']}")

r = run(camera(p90, 3.0, 3.0, blur=0.8, crop_top=120), m90)  # camera framing cuts the top
ok &= check("camera framing cuts top 40 rows -> not missing, reported as framing",
            not r["confirmed_missing_on_panel"] and "only panel rows" in r["framing"], r["framing"])

r = run(camera(p90, 0.6, 1.2, blur=0.5), m90)                # too little vertical resolution
ok &= check("0.6 px/row: fine field refuses, coarse still checks",
            r["fine_fields_used"] == 0 and r["coarse"]["status"] == "ok"
            and not r["coarse"]["missing_on_panel"], f"coarse ok={r['coarse'].get('ok_rows')}")

p110, m110 = panel(110)
r = run(camera(p110, 3.0, 3.0, blur=0.8), m110)
ok &= check("110 Hz / 1180 rows scan model (wrap + 24-line band) -> no unexpected faults",
            not r["unexpected_missing"] and not r["confirmed_duplicated"] and not r["confirmed_displaced_or_reordered"]
            and r["fine_A"]["expected_blank_rows"] >= 6,
            f"blank={r['fine_A']['expected_blank_rows']} never_shown={r['expected_by_scan_model']['rows_never_shown']}")

p120, m120 = panel(120)
r = run(camera(p120, 3.0, 3.0, blur=0.8, eye=1), m120, "right")
ok &= check("120 Hz right eye (rows shown twice by scan wrap) -> expected, no faults",
            not r["unexpected_missing"] and not r["confirmed_duplicated"], f"ok={r['fine_A']['ok_rows']}")

sys.exit(0 if ok else 1)
