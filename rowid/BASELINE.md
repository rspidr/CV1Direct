# Row-ID baseline measurements (no firmware changes)

Nothing here writes to the headset. Rates above 90 Hz use the Windows EDID override (registry, `cv1_override.ps1`
via `cv1direct\rate.ps1`); `cv1direct\rate.ps1 -Hz 90` removes it.

## Files

| File | What it does |
|---|---|
| `rowid.py gen` | Writes `patterns\pattern_<Hz>hz.png` (2160 x rows of that mode) + `.json` (timing, expected panel scan) + optional `_fNNN.png` frames |
| `rowid.py analyze` | Reads a photo, decodes every row code, compares with the scan model, writes a JSON report |
| `rowid.py sample` | Makes a simulated camera photo from a pattern (optionally with a skipped panel row) to check the analyser |
| `rowid.py compare` | One-line-per-eye table from several reports |
| `test_rowid.py` | Self-test: 12 simulated faults and camera artefacts |
| `show.ps1` | Shows a pattern 1:1 on the Rift (Rift as Windows monitor) and saves a screen grab for the PC-side check |
| `..\timing\setrate.ps1` | Sets the Rift monitor mode (now takes `-Height`, needed for 2160x1180 at 110 Hz) |

## Rates

| Rate | Pattern | Override (`cv1direct\rate.ps1 ...`) | Status |
|---|---|---|---|
| 90 | 2160x1200 | `-Hz 90` (removes override) | stock |
| 100 | 2160x1200 | `-Hz 100 -FrontPorch 15 -RowShift 112` | proven in SteamVR |
| 110 | 2160x1180 | `-Hz 110 -FrontPorch 15 -Rows 1180 -RowShift 213` | proven in SteamVR |
| 120 | 2160x1101 | `-Hz 120 -FrontPorch 3 -Rows 1101` | untested |
| 130 | 2160x1011 | `-Hz 130 -FrontPorch 3 -Rows 1011` | untested |
| 144 | 2160x912 | `-Hz 144 -FrontPorch 3 -Rows 912` | untested |

Untested modes may give a black or flickering headset. Recover with `cv1direct\rate.ps1 -Hz 90`.

## Camera setup (keep identical for every rate)

1. Cover the proximity sensor (between the lenses) with tape so the panels stay lit.
2. Fix headset and phone (tripod or clamp). Phone lens centred on the left Rift lens, about 1-2 cm away.
3. Pro/manual mode: manual focus on the pixel grid, lowest ISO, shutter 1/30 s or slower. The CV1 flashes
   each frame for about 2 ms; a fast shutter catches a partial frame (rolling shutter), which looks like
   missing rows.
4. Off: HDR, night mode, scene/AI enhance, digital zoom, beauty filters. Highest resolution, RAW or best JPEG.
5. Keep the rows level (grid overlay). The analyser was tested to 0.15 deg tilt.
6. Need at least 2 photo pixels per panel row for single-row checks. The report's `px/row` says what you got;
   below 2 only 16-row checks run.
7. Through the lens the picture curves near the edges. Rows that cannot be decoded are reported as
   `unverified`, never as missing. `rows in view` says which panel rows were judged.
8. Take 3 photos per rate. Do not move anything between rates.

## Reading results

- **90 Hz baseline**: expect `unexpected missing`, `duplicated`, `reordered` all `-`. Anything listed at 90 Hz
  comes from the camera setup; fix that before testing other rates.
- **Higher rates**: the black band and the rows the panel never shows are expected (listed under
  `expected_by_scan_model` in the report) and are not faults. A fault is anything in
  `unexpected missing` / `duplicated` / `reordered` that does not appear at 90 Hz with the same camera position,
  and that shows in all 3 photos.
- A single skipped row shows as `missing N` plus one block `reordered` (the rows on one side are one row off).
- `rows in view` and `px/row` must match across rates; if not, the camera moved.
- PC side: `show.ps1` saves `captures\screen_<Hz>hz.png`. It must be identical to the pattern; otherwise Windows
  scaled or cropped the picture before it left the PC, and the photo cannot judge the panel.
