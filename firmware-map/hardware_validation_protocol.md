# Hardware validation protocol: modified CV1 display controller (STM32F072VB + TC358870XBG)

Applies to every image built under `modified_firmware_design.md`, milestones M3–M7.

- Run the protocol **once per refresh rate** under test.
- Run the stock firmware first as the reference.
- Use a spare headset until stock and the 90 Hz entry both pass.

---

## 1. Equipment and setup

| Item | Use | Minimum spec |
|---|---|---|
| Logic analyser + PulseView | I2C2 (PB10/PB11), TE left/right, bridge INT, HPD | ≥ 8 ch, ≥ 24 MS/s |
| Oscilloscope | TE skew, photodiode response, DSI clock lane (optional) | 4 ch, ≥ 200 MHz. ≥ 2.5 GHz with D-PHY probe for the lane rate. |
| 2 × photodiode (e.g. BPW34 + 10 kΩ, or an amplified module) taped to the left and right lens centre | Actual panel emission timing and refresh | Rise time < 10 µs |
| Frequency counter (or scope counter) | Refresh and pixel clock in ppm | 7 digits |
| HDMI timing analyser / pass-through reader | Source pixel clock and totals | HDMI 1.4, ≥ 300 MHz |
| Differential probe at an HDMI breakout | Direct TMDS clock measurement, if no analyser | ≥ 1 GHz |
| Camera | Row counting (still), corruption (high-speed) | Still: macro, ≥ 24 MP. High-speed: ≥ 4× refresh (≥ 600 fps at 144 Hz). |
| 4 × thermocouples (K-type) + logger, IR camera | Thermal soak | ±1 °C, 1 sample per 10 s |
| USB HID host tools | Report 0x17 (raw registers), 0x1C (diagnostics snapshot and log), 0x0d / 0x09 (read only) | Existing `hidprobe.exe`; a 0x1C reader from M3 |
| PC tools | `timing\setrate.ps1`, `timing\nvedid.exe` (EDID the GPU holds), `timing\frametiming.exe` (compositor timing), `cv1direct\rate.ps1` | n/a |

### Test pattern (needed for §2.1, §2.7, §2.8)
Show it full screen on the Rift as a Windows monitor (`setrate.ps1 <Hz>`), the same way `timing\pattern.ps1` does. Per eye (1080 × 1200) it contains:
- **Row-ID barcode:** a 16-pixel-wide strip at the left and right edge of each eye. Every row encodes its own row number (0–1199) as 11 bits, plus 1 parity bit.
- **Rulers:** a numbered white line every 50 rows, and a 1-pixel red line on rows 0 and 1199.
- **Alternating 1-pixel black and white rows** in a 200-pixel-wide central column. This detects row doubling or merging.
- **Frame counter:** an 8-bit binary block that increments every frame, plus a vertical bar that moves 8 px per frame. This detects dropped, repeated and torn frames.
- **Colour patches:** R, G, B, white and grey ramps. These verify RGB888 with no swap.

Frame-accurate presentation needs a D3D flip-model window. A WinForms timer is only good enough for the static parts.

### Pre-test record
Fill these before testing:
- Firmware image SHA-256, timing entry index, EDID mode (`nvedid.exe` output).
- Headset serial, ambient temperature, GPU and driver version.
- Baseline captures: I2C2 boot capture and HID 0x17 register dump.

---

## 2. Test procedures

Each test has an ID used in the report template.

### T1: Active resolution (2160 × 1200)
1. Read back the bridge RX measured active size (address found per `tc358870_diagnostics_strategy.md` §3). Expect hActive 2160 and vActive = the configured rows.
2. Read the panel geometry: HID 0x09 (2160 × 1200) and the DCS `F2` setting (1080 × 1200 per panel).
3. Display the pattern and photograph each lens.
4. Decode the barcode at the top and bottom visible rows. Count the rulers.
5. Check the alternating-row column under magnification. Expect no row doubled or missing.

**Pass:** the RX reports 2160 × configured rows; each eye shows rows 0 … (rows − 1) exactly once, in order; both edge lines visible; the alternating-row column intact.

### T2: Actual panel refresh rate
1. Photodiode on the lens to scope channel 1. Measure the flash period over ≥ 1000 frames with the counter.
2. Cross-check with the TE line if accessible, the bridge `0x85C1`, SteamVR `Current headset frequency` / `frametiming.exe`, and the diag snapshot.

**Pass:** photodiode period = 1 / configured refresh ± 0.1 %; all four sources agree within 0.1 %; `0x85C1` inside the firmware class bucket for that rate.

### T3: HDMI pixel clock
1. HDMI analyser: read the pixel clock, hTotal, vTotal and porches. Or use a differential probe on the TMDS clock pair (TMDS clock = pixel clock at 8 bpc).
2. Compare with the EDID mode (`nvedid.exe`) and with `hTotal × vTotal × measured refresh`.

**Pass:** measured clock = configured ± 0.05 %; ≤ 297.0 MHz datasheet limit (the 110 Hz entry at 297.4–297.5 MHz is a documented exception, logged as **AT LIMIT**); totals and porches exactly as configured.

### T4: DSI lane rate
1. Register readback over report 0x17: `0x02AC` and `0x04AC` FBD. Expected lane rate = (FBD + 1) × 5 Mbps.
2. If a ≥ 2.5 GHz scope or D-PHY analyser is available, measure the clock-lane frequency at the panel flex. Expect lane rate / 2 (492.5 MHz for 985 Mbps). Check HS bursts and LP-11 between lines.
3. Compute the lane need: `(810 + hblank_bc) × 8 / line_time`.

**Pass:** both links read the same FBD; the measured clock lane is within 0.1 % of expected; lane rate ≤ 1000 Mbps; lane rate ≥ computed need.

### T5: PLL stability
1. HDMI side: sample `0x8520` at 10 Hz for 1 h through the diag snapshot. Count lock losses (`LOCK_LOST`). Watch `CLK_INT 0x8503` change events.
2. DSI side: confirm `0x02A0/0x04A0 = 3` throughout; FBD unchanged.
3. Jitter: build a TE or photodiode period histogram over ≥ 100,000 frames. Optionally measure clock-lane period jitter on the scope.
4. Stress events: GPU mode switch away and back, HDMI replug, USB replug.

**Pass:** zero LOCK_LOST in 1 h steady state; after every stress event, `LOCK_OK` within 2 s and the picture restored with no re-init loop; period jitter (p-p) < 1 µs; no `REINIT` / `FALLBACK` log entries in steady state.

### T6: Both-panel synchronisation
1. Photodiodes on both lenses (and/or TE L/R) on two scope channels. Measure the flash-start skew over ≥ 10,000 frames.
2. Register check: DSI0 and DSI1 PLL, line period, HSW and HBP identical (`+0x200` copies).
3. Visual: the frame-counter block shows the same value in both eyes on high-speed camera frames.

**Pass:** skew mean < 1 line time (7.5 µs at 90–110 Hz) and max < 2 line times; register pairs identical; counters always equal.

### T7: Vertical cropping
1. From the T1 photos, record the first and last row ID visible per eye. Record the height in panel rows of any black or grey band and its position.
2. Compare with the expected panel-scan model. The panel starts latching 222 lines after VSYNC and always scans 1200 rows:

   | Item | Expected |
   |---|---|
   | Band / line height | = vertical blank lines |
   | Band / line position | panel row (vTotal − 222) |
   | Unreached rows when vTotal < 1200 | 1200 − vTotal |

**Pass:** visible rows, band height and band position match the table in §3 for that rate, ± 1 row; no unexpected cropping at the top or bottom.

### T8: Frame corruption
1. High-speed camera on one lens, ≥ 4× refresh, 10 s per run, 3 runs.
2. Step through the frames. Count frame-counter skips (dropped frames), repeats, tears (two counter values in one frame outside the expected band), and colour or position errors.
3. Static check: compare the photographed colour patches against the source (no channel swap, no banding beyond 8 bit).
4. Logs: `frametiming.exe` dropped/reprojected counts (the GPU side); diag `I2C_ERR` / `ASSERT` counters.

**Pass:** zero corrupted frames attributable to the display path; zero tears outside the expected band region (§3); dropped or repeated frames only when `frametiming.exe` also shows the GPU missing frames; no `ASSERT` / `I2C_ERR`.

### T9: Long-duration thermal stability
1. Thermocouples on the TC358870 package top, the STM32, the panel flex / driver area, and ambient near the headset.
2. Run the pattern (or a VR scene) at the rate under test for **4 h**. Log temperatures every 10 s, the diag snapshot every 10 s, and the photodiode period every 60 s. Take an IR camera image at 0, 1, 2 and 4 h.
3. Repeat at the highest rate in the image, at ambient ≥ 30 °C if possible.

**Pass:**
- Temperatures plateau: slope < 0.5 °C over the last 30 min.
- TC358870 case temperature leaves margin to Tj 125 °C (abs max) and is consistent with Ta ≤ 70 °C (datasheet). Flag a case temperature > 85 °C.
- STM32 within its −40…85 °C (T6) range.
- No change versus the 90 Hz stock baseline larger than +5 °C on the bridge.
- Zero LOCK_LOST, REINIT and FALLBACK events over the 4 h.
- Refresh drift < 0.01 %.
- T1 and T8 re-run at the end still pass.

Datasheet reference power is 520 mW at 4K30 (≈ 297 MHz class), so a large rise above the stock baseline indicates a fault, not normal load.

---

## 3. Expected results per refresh rate

The values match the configured timing entries (2240 hTotal, 297 MHz ceiling) and the project's measured panel behaviour. "Full" means all 1200 rows reach the panel. Above about 110 Hz, full rows exceed the HDMI and DSI limits (`feasibility_full_rows_above_90hz.md`). A pass there is a **reduced-row pass**: the configured rows are displayed correctly, and it is never a full-resolution pass.

| Rate | vTotal / blank | Pixel clock | Lane rate (FBD) | Rows to panel | Expected band / cropping (T7) | Full-res verdict possible? |
|---|---|---|---|---|---|---|
| 90 | 1472 / 272 | 296.76 MHz | 985 (0xC4) | 1200 | none | **Yes**: reference |
| 100 | ≤ 1325 / ≤ 125 | ≤ 297 MHz (296.8 at vT 1325) | 985 | 1200 | band = blank lines at panel row vTotal − 222. Size depends on the entry chosen. | **Yes** |
| 110 | 1207 / 7 | 297.4–297.5 MHz (AT LIMIT) | 985 | 1200 | thin 7-row line at panel row 985 | **Yes**, at the 297 MHz edge |
| 120 | 1109 / 8 | 298.0 MHz | 985 | 1101 | 99 unreached rows: black strips top and bottom per the driver setting; 8-row line | **No**: reduced-row pass only (92 %) |
| 130 | 1019 / 8 | 296.76 MHz | 985 | 1011 | 181 unreached rows, strips; 8-row line | **No**: 84 % |
| 144 | 920 / 8 | 296.76 MHz | 985 | 912 | 280 unreached rows, strips; 8-row line | **No**: 76 % |

### Success at each rate
- **90 Hz:** T1–T9 pass with no band; results match the stock-firmware baseline within measurement error. Any deviation is a regression.
- **100 Hz:** T1–T9 pass; T7 band exactly as computed for the entry; pixel clock ≤ 297 MHz; 4 h soak clean.
- **110 Hz:** T1–T9 pass; T3 logged AT LIMIT. Additionally, T5 must show zero lock losses over the full 4 h soak, because there is no clock margin. Any lock loss fails 110 Hz full-row operation for that unit.
- **120 / 130 / 144 Hz:** T2–T6, T8 and T9 pass. T1 and T7 pass against the **reduced** row count in the table. Report as "reduced-row pass (N rows)". A claim of 1200 rows at these rates is a test failure by definition.

### Automatic fail at any rate
- A pixel clock above the configured value + 0.05 %.
- Different PLL or timing registers on the two links.
- Any `FALLBACK` during steady state.
- Rows out of order or duplicated in the pattern.
- A thermal run-away (no plateau).
- A headset that does not recover by power cycle. Stop all testing and run the recovery drill.

---

## 4. Test report template

Copy this section once per refresh rate.

```
CV1 DISPLAY CONTROLLER — HARDWARE VALIDATION REPORT
=====================================================
Report ID:            ______________   Date: __________   Tester: __________
Headset serial:       ______________   Unit role: [ ] spare  [ ] primary
Firmware image:       SHA-256 ________________________________  (stock? [ ] yes [ ] no)
Timing entry index:   ____   Refresh under test: ____ Hz
EDID mode (nvedid):   ____ x ____  hTotal ____  vTotal ____  pclk ______ MHz
GPU / driver:         ______________ / ______
Ambient temperature:  ____ °C   Baseline report ID (stock 90 Hz): ______________

-----------------------------------------------------------------------------
ID  Test                     Expected                 Measured            Result
-----------------------------------------------------------------------------
T1  Active resolution        2160 x ____ rows         RX: ____ x ____     [P][F]
    Rows visible L / R       0..____ / 0..____        ____ / ____
    Alternating-row column   intact                   ________
T2  Refresh (photodiode)     ______ ms ±0.1 %         ______ ms           [P][F]
    0x85C1 / SteamVR / diag  bucket ___ / ___ Hz      ___ / ___ / ___
T3  HDMI pixel clock         ______ MHz ±0.05 %       ______ MHz          [P][F][AT LIMIT]
    hTotal / vTotal          ____ / ____              ____ / ____
T4  DSI lane rate            FBD 0x__ = ____ Mbps     L 0x__  R 0x__      [P][F]
    Clock lane (if probed)   ______ MHz               ______ MHz
    Lane need (computed)     ≤ configured              ______ Mbps
T5  PLL stability (1 h)      0 LOCK_LOST              ____ events         [P][F]
    Period jitter p-p        < 1 µs                   ______ µs
    Stress recoveries        all < 2 s                replug __ / mode __ / USB __
T6  L/R synchronisation      mean < 1 line            mean ____ µs        [P][F]
                             max < 2 lines            max  ____ µs
    Register pairs equal     yes                      ________
T7  Vertical cropping        band ___ rows @ row ___  ___ rows @ row ___  [P][F]
    Unreached rows           ____                     ____
T8  Frame corruption         0 display-path errors    drops __ rep __ tears __  [P][F]
    GPU-side drops (frametiming) —                    ____
    ASSERT / I2C_ERR         0 / 0                    ____ / ____
T9  Thermal soak (4 h)       plateau, no events       [P][F]
    TC358870 case            plateau ____ °C (Δ vs stock ____ °C)
    STM32 / panel area       ____ °C / ____ °C
    LOCK_LOST/REINIT/FALLBACK 0/0/0                   ____ / ____ / ____
    Refresh drift            < 0.01 %                 ______ %
-----------------------------------------------------------------------------
OVERALL:  [ ] FULL-RESOLUTION PASS   [ ] REDUCED-ROW PASS (____ rows)
          [ ] FAIL — failed tests: ______________________________
Attachments: photos (T1/T7), scope captures (T2/T5/T6), HS video (T8),
             thermal log + IR images (T9), diag log dump (0x1C), I2C2 capture
Notes / anomalies:
______________________________________________________________________________
Recovery drill performed after test: [ ] yes  result: ______________
```
