# Feasibility study: full 2160 × 1200 active at 100 / 110 / 120 / 130 / 144 Hz

Hardware: STM32F072VB controller, Toshiba TC358870XBG bridge (1 × HDMI RX into 2 × 4-lane MIPI DSI), two 1080 × 1200 OLED panels (CV1).

This study extends `high_refresh_analysis.md`. It adds 130 Hz, and it replaces the earlier "likely spec" limits with values confirmed from the public datasheet.

Ground rule: a target passes **only** if every figure is inside a documented hardware limit. Firmware can change register values; it cannot raise an interface's maximum clock or lane rate.

---

## 1. Hard limits used

| Limit | Value | Source |
|---|---|---|
| HDMI RX maximum clock | **297 MHz** | TC358870XBG datasheet Rev 1.53, features: "Maximum HDMI clock speed: 297 MHz"; up to 7.2 Gbps of video |
| DSI TX | **2 links × 4 data lanes, ≤ 1 Gbps per lane**, DSI v1.1 | Datasheet |
| Width per link | ≤ 2048 px per half, plus overlap | Datasheet |
| Link skew | DSI0 to DSI1 H-sync < 10 ByteClk | Datasheet |
| Bridge refclk | 40–50 MHz (CV1: 40 MHz) | Datasheet / firmware |
| Compression | none (no DSC). The DSI 1.1 era predates DSC. | Datasheet feature list |
| Panel rows per frame | exactly 1200; extra rows are dropped | Measured |
| Panel minimum vertical blank | **7 lines** (6 flickers) | Measured |
| Panel active width | 1080 per eye (2160 total). Other widths go black. | Measured |
| Pixel format | RGB888, 24 bpp | Firmware |
| Firmware DSI guard (reference only, changeable) | DSI DDR clock 350–550 MHz (lane rate 700–1100 Mbps); panel pixel clock ≤ 319 MHz | Firmware asserts |

The panels' own maximum DSI input rate is **not documented**. It is assumed to be ≥ the bridge limit, which is the optimistic case.

---

## 2. Formulas
- `pclk = hTotal × vTotal × refresh`
- HDMI TMDS link rate = `pclk × 10 bit × 3 channels`. Video payload = `pclk × 24 bit`.
- DSI payload per link = `(pclk / 2) × 24`. Per lane = that / 4.
- **Lane rate actually needed** (the real constraint): one DSI line must fit in one HDMI line time. Per lane, a line is 1080 px × 3 B / 4 = **810 byte clocks** of pixels, plus horizontal overhead (sync, porch, packet header/CRC, LP↔HS transitions).

  `lane_rate ≥ (810 + overhead) × 8 / line_time`
  - The stock CV1 overhead is 927 − 810 = **117 byte clocks**.
  - An aggressive minimum of **40 byte clocks** is used as the best case. It is not measured.
- PLL: `lane_rate = (FBD + 1) × 5 Mbps` (register `0x02AC`/`0x04AC`, 40 MHz refclk). DSI DDR clock = lane_rate / 2.
- Three blanking cases per rate:
  - **A:** stock blanking, 2240 × 1472.
  - **B:** minimum measured vertical blank, 2240 × 1207 (1200 + 7).
  - **C:** B plus horizontal blank cut to 40 px, 2200 × 1207. A theoretical best case: the CV1 measured hTotal ≠ 2240 as failing.

---

## 3. Results

Columns:
- **pclk:** pixel clock, MHz.
- **Line:** line rate, kHz.
- **TMDS:** total HDMI TMDS link rate, Gbps.
- **Payload:** HDMI video payload, Gbps.
- **DSI/link:** DSI payload per link, Gbps.
- **Pay/lane:** raw payload per lane, Mbps.
- **Need (40):** lane rate needed with 40 byte clocks of overhead, Mbps.
- **Need (117):** lane rate needed with the stock 117 byte clocks, Mbps.
- **PLL:** minimum FBD for the 40-bc need, with the resulting lane rate and DDR clock.

| Hz | Case | hTotal × vTotal | pclk | Line | TMDS | Payload | DSI/link | Pay/lane | Need (40) | Need (117) | PLL: FBD (Mbps) / DDR MHz | Within spec? |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 90 | A stock | 2240 × 1472 | **296.8** | 132.48 | 8.90 | 7.12 | 3.56 | 890 | 901 | 982 | 0xB4 (905) / 452. Stock uses 0xC4 (985) | ✅ |
| 100 | A | 2240 × 1472 | 329.7 | 147.20 | 9.89 | 7.91 | 3.96 | 989 | 1001 | 1092 | 0xC8 (1005) / 502 | ❌ HDMI, DSI |
| 100 | **B** | 2240 × 1207 | **270.4** | 120.70 | 8.11 | 6.49 | 3.24 | 811 | 821 | 895 | 0xA4 (825) / 412 | ✅ |
| 100 | C | 2200 × 1207 | 265.5 | 120.70 | 7.97 | 6.37 | 3.19 | 797 | 821 | 895 | 0xA4 (825) / 412 | ✅ |
| 110 | A | 2240 × 1472 | 362.7 | 161.92 | 10.88 | 8.70 | 4.35 | 1088 | 1101 | 1201 | 0xDC (1105) / 552 | ❌ HDMI, DSI |
| 110 | **B** | 2240 × 1207 | **297.4** | 132.77 | 8.92 | 7.14 | 3.57 | 892 | 903 | 985 | 0xB4 (905) / 452 | ⚠ HDMI +0.13 % over 297. Measured working at 297.5 MHz. |
| 110 | C | 2200 × 1207 | 292.1 | 132.77 | 8.76 | 7.01 | 3.51 | 876 | 903 | 985 | 0xB4 (905) / 452 | ✅ on paper. hTotal 2200 failed on this CV1. |
| 120 | A | 2240 × 1472 | 395.7 | 176.64 | 11.87 | 9.50 | 4.75 | 1187 | 1201 | 1310 | 0xF0 (1205) / 602 | ❌ |
| 120 | B | 2240 × 1207 | 324.4 | 144.84 | 9.73 | 7.79 | 3.89 | 973 | 985 | 1074 | 0xC4 (985) / 492 | ❌ HDMI (+9 %) |
| 120 | C | 2200 × 1207 | 318.6 | 144.84 | 9.56 | 7.65 | 3.82 | 956 | 985 | 1074 | 0xC4 (985) / 492 | ❌ HDMI (+7 %). DSI only fits with ≤ 40 bc overhead. |
| 130 | A | 2240 × 1472 | 428.6 | 191.36 | 12.86 | 10.29 | 5.14 | 1286 | 1301 | 1419 | 0x104 (1305) / 652 | ❌ |
| 130 | B | 2240 × 1207 | 351.5 | 156.91 | 10.54 | 8.44 | 4.22 | 1054 | 1067 | 1164 | 0xD5 (1070) / 535 | ❌ HDMI (+18 %), DSI (+7 %) |
| 130 | C | 2200 × 1207 | 345.2 | 156.91 | 10.36 | 8.28 | 4.14 | 1036 | 1067 | 1164 | 0xD5 (1070) / 535 | ❌ HDMI (+16 %), DSI (+7 %) |
| 144 | A | 2240 × 1472 | 474.8 | 211.97 | 14.24 | 11.40 | 5.70 | 1424 | 1441 | 1572 | 0x120 (1445) / 722 | ❌ |
| 144 | B | 2240 × 1207 | 389.3 | 173.81 | 11.68 | 9.34 | 4.67 | 1168 | 1182 | 1289 | 0xEC (1185) / 592 | ❌ HDMI (+31 %), DSI (+18 %) |
| 144 | C | 2200 × 1207 | 382.4 | 173.81 | 11.47 | 9.18 | 4.59 | 1147 | 1182 | 1289 | 0xEC (1185) / 592 | ❌ HDMI (+29 %), DSI (+18 %) |

### 3.1 Ceilings with full 1200 rows
| Binding limit | Max refresh |
|---|---|
| HDMI 297 MHz, hTotal 2240, vTotal 1207 | **109.9 Hz** |
| HDMI 297 MHz, hTotal 2200, vTotal 1207 (theoretical) | 111.8 Hz |
| DSI 1000 Mbps/lane, 40 bc overhead, vTotal 1207 (ignoring HDMI) | 121.8 Hz |
| DSI 1000 Mbps/lane, stock 117 bc overhead | 111.1 Hz |

**HDMI is the binding limit.** DSI would allow at most about 122 Hz even if the input were unlimited.

### 3.2 Most active rows that fit inside 297 MHz (hTotal 2240, 7-line blank)
| Hz | Max vTotal | Max active rows | Of 1200 |
|---|---|---|---|
| 100 | 1325 | 1200 (fits; up to 125 blank lines possible) | 100 % |
| 110 | 1205 | 1198 | 99.8 % |
| 120 | 1104 | 1097 | 91 % |
| 130 | 1019 | 1012 | 84 % |
| 144 | 920 | 913 | 76 % |

These agree with the reduced-row modes that run on the headset: 1196 rows at 110, 1101 at 120, 1011 at 130 and 912 at 144, all at the stock clock.

---

## 4. PLL requirements
- **HDMI side:** no PLL setting exists for the input clock. The RX PHY locks to the TMDS clock up to 297 MHz. Above that it is out of specification, and firmware cannot change it. `SYS_FREQ` / `LOCKDET_REF` only describe the 40 MHz refclk.
- **DSI side:** the FBD step is 5 Mbps. Every **in-spec** target needs FBD between `0xA4` (825 Mbps, 100 Hz case B) and `0xC4` (985 Mbps, stock). That is inside both the datasheet 1 Gbps limit and the firmware's 700–1100 Mbps guard.
  - The 120 Hz cases need 985 Mbps with only 40 bc of overhead. With the stock 117 bc they need 1074 Mbps, which is over spec.
  - 130 Hz and 144 Hz need FBD `0xD5` (1070) to `0xEC` (1185). That is **above the 1 Gbps lane limit**.
- **The firmware's two coded lane rates** (950 / 985) and its single timing entry are configuration, not physics. A modified table could select 825–1000 Mbps. That does not move the HDMI ceiling.

## 5. Synchronization constraints
1. **One input clock for both eyes.** The splitter feeds DSI0 and DSI1 from the same HDMI line. Both links must run identical PLL and timing values (`+0x200` copies). Skew is < 10 ByteClk by design, so dual-link sync is **not** a limit at any rate. No per-eye timing or staggered scan is possible either.
2. **The line rate must match on both sides.** The bridge has only a small line buffer and does not resync inside a frame. The DSI line period (`0x0170`) must equal the HDMI line time within about ±0.2 %. That is measured: 296.75–298.0 MHz works and 298.5 MHz fails at stock settings.
   - Each refresh rate therefore needs its own derived `0x0170`, `0x018C` and `0x0190` (firmware table entry), **or** a vTotal chosen to keep the stock line rate.
   - The second option is what makes 110 Hz work today: 1207 lines × 110 Hz = 132.77 kHz, which equals the stock 132.8 kHz line rate.
3. **Vertical timing passes through.** Frames follow HDMI VSYNC. The panel needs ≥ 7 blank lines. It latches rows starting 222 lines after VSYNC and scans exactly 1200 rows, so any vTotal < 1422 overlaps scans. The overlap shows as the red line / band at every rate above about 94 Hz.
4. **Panel flash (persistence)** is fixed at about 272 line-times by the headset. Writes to that setting through USB report 0x0d are ignored. It does not affect bandwidth, but it is a visual constraint at short frame times.

---

## 6. Verdict per target (full 2160 × 1200, within documented specs)

| Target | Pixel clock (best case) | Lane rate (best case) | HDMI 297 MHz | DSI 1 Gbps | Verdict |
|---|---|---|---|---|---|
| **100 Hz** | 265.5–270.4 MHz | 821 Mbps | ✅ | ✅ | **Feasible within spec.** Needs vTotal ≤ 1325 at the stock line rate, or a matching DSI timing entry. |
| **110 Hz** | 292.1–297.4 MHz | 903 Mbps | ✅ / at limit (+0.13 %) | ✅ | **Feasible at the edge.** Runs today at 297.5 MHz with 1200 rows. No margin left. |
| **120 Hz** | ≥ 318.6 MHz | ≥ 985 Mbps (40 bc) | ❌ +7 % | ⚠ only with an unrealistic 40 bc overhead | **Not feasible.** The HDMI receiver limit is exceeded. |
| **130 Hz** | ≥ 345.2 MHz | ≥ 1067 Mbps | ❌ +16 % | ❌ +7 % | **Not feasible.** Both interfaces exceeded. |
| **144 Hz** | ≥ 382.4 MHz | ≥ 1182 Mbps | ❌ +29 % | ❌ +18 % | **Not feasible.** Both interfaces exceeded. |

What would be needed for 120–144 Hz with full rows: these are hardware changes, not firmware changes.
- A bridge with an HDMI 2.0 receiver (≥ 400 MHz) and DSI lanes ≥ 1.2 Gbps, or DSC on both ends.
- Panels whose driver IC accepts those rates. Not documented for the CV1 panels.

**Within the existing hardware**, rates above 110 Hz are only reachable by giving up active rows (§3.2). That trade-off is already in use: 120 / 130 / 144 Hz with 1101 / 1011 / 912 rows.

## 7. Assumptions and gaps
- The 40-byte-clock DSI overhead is a best-case assumption. Real D-PHY HS entry/exit plus packet headers is likely 60–120 bc, which makes 120 Hz worse.
- The panel driver IC's maximum input lane rate and minimum horizontal blank are undocumented.
- The datasheet's 297 MHz is a rated limit. Individual parts may lock slightly above it; this headset stops between 298.0 and 298.5 MHz. Do not plan on margin above the rating.
