# CV1 high-refresh analysis: full 1200 rows at 90 / 100 / 110 / 120 / 144 Hz

Sources:
- Firmware: `CV1_HMD_firmware_map.md`, decoded by static analysis and emulation.
- Measurements: headset tests from 2026-12-07 to 2026-12-09, run with `rate.ps1` and `cv1_override.ps1`.

Tags:
- **[O]** Observed in firmware code.
- **[E]** Emulated register output.
- **[M]** Measured on the headset.
- **[I]** Inferred, or a datasheet figure not verified here.

## 1. Main result

**Full 1200 active rows top out at about 110–113 Hz. This is a hardware limit: the HDMI pixel clock and the DSI lane rate.**

- The stock firmware lands exactly on 110 Hz by coincidence of its programmed line rate.
- 120 Hz with full rows would need firmware changes. It would also need the DSI-TX and HDMI-RX of the TC358870 to run past their likely specs.
- 144 Hz with full rows is impossible on this hardware. Firmware cannot change that.

## 2. How the bridge pins the line rate (firmware) [O/E]

`0x0800E24C` programs both DSI links from the panel's single timing entry (2160×1200, HFP 8 / HSW 32 / HBP 40, VFP 50 / VSW 2 / VBP 220, 90 Hz, 985 Mbps). The pixel clock is not written to the bridge directly. Emulation runs with altered timing tables show three registers that depend on the timing:

| Register (DSI0 / DSI1) | Stock value | Depends on | Meaning [I] |
|---|---|---|---|
| `0x0170` / `0x0370` | `0x39F` = 927 | htotal, vtotal, Hz, lane rate | DSI line period in byte clocks |
| `0x018C` / `0x038C` | `0x0E` = 14 | HSW and pixel clock | HSW in byte clocks |
| `0x0190` / `0x0390` | `0x11` = 17 | HBP and pixel clock | HBP in byte clocks |

Other facts:
- Vertical timing is never written. Frames follow the HDMI VSYNC.
- The DSI byte clock is 985 / 8 = 123.125 MHz. So 927 byte clocks give **132.82 kHz**, which equals an HDMI clock of **297.5 MHz at htotal 2240**.

This explains three measured results [M]:

1. **The clock window is 296.75–298.0 MHz.** 298.5, 299.5, 302, 310, 319 and 320 MHz all failed. The HDMI line must match the DSI line within about ±0.2%. The bridge has only a small line buffer and never resyncs within a frame [I].
2. **htotal must stay 2240 and active width 2160.** HBlank 56 failed, and widths 1800 and 1960 failed. HSW and HBP byte counts and the splitter (`0x5008` = 3240 B) are fixed.
3. **Only vertical blanking can change.** Refresh = 132.8 kHz / vtotal. At 110 Hz, vtotal 1207 gives 132.77 kHz, which matches the programmed line rate. That is why `-Hz 110 -ClockMHz 297.5 -Rows 1200` works with every row.

## 3. Comparison table (full 1200 active rows, 24 bpp, 4 lanes per eye)

Lane-rate assumptions:
- Each DSI link carries 1080 px × 3 B = 3240 B per line, or 810 byte clocks per lane. About 2 more byte clocks per lane go to packet header and CRC [I].
- "Lane min" is the lane rate needed for that payload plus horizontal overhead.
- An overhead of 40 byte clocks is aggressive [I]. 119 is the stock overhead.
- The minimum vertical blanking of 7 lines is measured [M]: 6 lines flickers.

| Hz | Blanking | htotal × vtotal | Pixel clock (MHz) | Line rate (kHz) | Line time (µs) | DSI payload at 985 Mbps | Lane min (40 bc) | Lane min (stock 119 bc) |
|---|---|---|---|---|---|---|---|---|
| 90 | stock (V 272) | 2240 × 1472 | **296.8** | 132.48 | 7.548 | 87% | 903 | 985 |
| 90 | V 7 | 2240 × 1207 | 243.3 | 108.63 | 9.206 | 72% | 740 | 807 |
| 100 | stock | 2240 × 1472 | 329.7 | 147.20 | 6.793 | 97% | 1003 | 1094 |
| 100 | V 7 | 2240 × 1207 | 270.4 | 120.70 | 8.285 | 80% | 823 | 897 |
| 110 | stock | 2240 × 1472 | 362.7 | 161.92 | 6.176 | 107% ✗ | 1104 | 1203 |
| **110** | **V 7** | **2240 × 1207** | **297.4** | **132.77** | 7.532 | 88% | 905 | **987** |
| 110 | H 40, V 7 | 2200 × 1207 | 292.1 | 132.77 | 7.532 | 88% | 905 | 987 |
| 120 | stock | 2240 × 1472 | 395.7 | 176.64 | 5.661 | 117% ✗ | 1204 | 1313 |
| 120 | V 7 | 2240 × 1207 | 324.4 ✗ | 144.84 | 6.904 | 96% | 987 | 1076 |
| 120 | H 40, V 7 | 2200 × 1207 | 318.6 ✗ | 144.84 | 6.904 | 96% | 987 | 1076 |
| 144 | stock | 2240 × 1472 | 474.8 ✗ | 211.97 | 4.718 | 140% ✗ | 1445 | 1575 |
| 144 | V 7 | 2240 × 1207 | 389.3 ✗ | 173.81 | 5.753 | 115% ✗ | 1185 | 1292 |
| 144 | H 40, V 7 | 2200 × 1207 | 382.4 ✗ | 173.81 | 5.753 | 115% ✗ | 1185 | 1292 |

✗ marks a value past a hardware limit (§4): HDMI above about 297–300 MHz, or DSI payload above 100%.

Ceilings:

| Ceiling | Max rate with full rows |
|---|---|
| HDMI 297 MHz, htotal 2240, vtotal 1207 | 109.9 Hz |
| HDMI 297 MHz, htotal 2200, vtotal 1207 | 111.8 Hz |
| HDMI 300 MHz, htotal 2240, vtotal 1207 | 111.0 Hz |
| HDMI 300 MHz, htotal 2200, vtotal 1207 | 113.0 Hz |
| DSI payload only at 1000 Mbps/lane, zero horizontal overhead, vtotal 1207 | 127.5 Hz |

## 4. Hardware limits (firmware cannot remove these)

| Limit | Value | Basis |
|---|---|---|
| HDMI-RX max TMDS / pixel clock | ~297–300 MHz | [I] TC358870 is an HDMI 1.4b receiver, 4K30 class. The firmware EDID HDMI VSDB declares 300 MHz [O] |
| DSI-TX lane rate | ≤ ~1.0 Gbps per lane, 4 data lanes per link | [I] datasheet class. Stock already uses 985 Mbps [O] |
| Link topology | 1 HDMI input, internal splitter, 2 × 4-lane DSI | [O] One input means one pixel clock. Each panel gets half of every line, so the eyes cannot have separate timing |
| Panel rows per frame | exactly 1200 (extra rows dropped) | [M] |
| Panel minimum vertical blank | 7 lines (6 flickers) | [M] Likely a limit of the panel's driver IC |
| Panel active width per eye | 1080 (2160 total) | [M] Other widths black. The splitter and the `F2` command fix 1080 × 1200 [O] |
| Panel max line rate / DSI input rate | unknown | Never exceeded: the stock line rate has never been changed |
| Refclk | 40 MHz | [O] `SYS_FREQ` = 0x0FA0. Fixes the PLL step |

**Consequence:** the frame rate with full rows is at most (HDMI clock cap) / (htotal × 1207) ≈ **110–113 Hz**. 120 Hz needs at least about 318 MHz HDMI even with 40-pixel horizontal blanking. 144 Hz needs at least about 382 MHz HDMI and at least about 1185 Mbps per DSI lane. Both are past the chip.

## 5. Firmware-configurable parameters (need a modified STM32 image)

| Parameter | Where | Stock | Range / effect |
|---|---|---|---|
| DSI lane rate | Panel timing field +0x16 → FBD in `0x02AC`/`0x04AC` = `0x7000 \| FBD` | 985 Mbps (FBD `0xC4`) | Lane rate = (FBD + 1) × 5 Mbps. The firmware assert allows 700–1100 Mbps, but only 950 and 985 are coded. Any other value asserts and sets FBD 0 [O]. Chip spec is ≤ ~1000 [I], so the real headroom is FBD `0xC7` = 1000 Mbps (+1.5%) |
| DSI line period, HSW, HBP | `0x0170`, `0x018C`, `0x0190` (×2 links), computed from the panel table | 927 / 14 / 17 byte clocks | A new table entry (for example 2240 × 1207 @ 110, or 2200 × 1207 @ 112) re-derives them. This only moves the window centre. It cannot beat the HDMI cap |
| Panel timing table | `get_timing` of v3/4/5 at `0x08011E50` (immediate constants), `num_timings` = 1 | 1 entry, 90 Hz | Adding entries lets `0x08012A0C(refresh)` pick one per refresh class. That gives a correct DSI line for each rate without a clock-window match |
| Refresh classes | Display task `0x0800F12C` (`0x85C1` period buckets) | 60/75/82/90/96/100/105/110 | Hardcoded constants. Rates outside these keep the previous class |
| Pixel-clock sanity check | `0x0800E24C` | ≤ 319 MHz (panel table) | Assert only. It is computed from the table, not from the input |
| EDID limits | `0x0801223C` / `0x080123E8` | V 56–120 Hz, H 30–150 kHz, 320 MHz range, 300 MHz TMDS | Firmware-generated. Already worked around on the PC side with a Windows override [M] |
| Panel flash / persistence | Panel `init`/`shutter`: DCS `B2`, `CA`, `B6`, `CB` | `B2 00 0E 04 B0`; persistence argument 0x111 = 273 lines | The fixed flash of about 272 line-times (HID 0x0d, writes ignored) causes the red line and bar above 90 Hz [M]. The `B2` value is the likely firmware knob [I] |
| Vertical porches on the DSI side | Not programmed | follows HDMI | Already fully controllable from the PC |

## 6. Dual-link synchronization [O]

- **Same clock and timing:** DSI0 and DSI1 get identical PLL and timing values in one loop (`+0x200` register offset). They start back to back (`0x011C`, then `0x031C`).
- **Same commands:** `CMD_SEL 0x0500 = 0x000C` sends panel commands to both links.
- **Same line source:** the splitter (`0x5000`/`0x5080`, 3240 B each) feeds both links from the same HDMI line, so both eyes are line-locked by design.
- **Tearing-effect output:** DCS `35 01` turns on the panel's TE output. PE7 timestamps frames. In video mode it does not gate output.
- **Implication:** synchronization is not a limit at higher rates. But every timing change hits both panels the same way. No per-eye blanking and no staggered scan are possible.

## 7. Per-rate verdict (full 1200 rows)

| Hz | Stock firmware | With a modified firmware timing table | Hardware verdict |
|---|---|---|---|
| 90 | ✅ stock | ✅ | OK. Margin: 87% DSI payload, 296.8 MHz |
| 100 | ✅ rows fit, but the stock line rate forces vtotal 1328 (bar/red-line artifact from the 272-line flash) [M] | ✅ vtotal 1207 at 270 MHz, flash re-timed via `B2` [I] | OK |
| 110 | ✅ 297.5 MHz, vtotal 1207, all rows [M] | ✅ table entry centred on 110 | At the limit: HDMI ~297 MHz, DSI 88% |
| 120 | ❌ 319 MHz failed [M] | ❌ needs ≥ 318 MHz HDMI and ≥ 987 Mbps with only 40 byte clocks of overhead | Past the HDMI-RX spec. DSI also borderline |
| 144 | ❌ | ❌ | Impossible: ≥ 382 MHz HDMI, ≥ 1185 Mbps/lane |

The only routes past ~113 Hz that keep 1200 rows lower the bits per line. That means DSC or reduced colour depth. Neither the stock TC358870 configuration nor the panel init shows support for either [I]. All measured rates above 110 Hz (115–165 Hz) trade rows away, as expected.

## 8. Open questions

- Confirm the TC358870 HDMI-RX maximum clock and DSI-TX maximum lane rate from the datasheet.
- The exact formula for `0x0170`: it tracks the line period in byte clocks within 2–10 counts; the HFP dependence is not linear.
- The panel IC's maximum DSI input rate and its minimum horizontal blanking are unknown.
- Whether `B2` (and its argument 273) sets the flash length in lines. Untested; it would need a firmware change.
