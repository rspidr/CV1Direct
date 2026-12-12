# TC358870XBG register-level configuration reference (CV1 dual-panel)

## Source basis
- **The official datasheet** (Rev 1.53, public) has **no register map**. It gives only these limits:
  - HDMI ≤ 297 MHz.
  - Refclk 40–50 MHz.
  - DSI 1.1, 2 links × 4 lanes × ≤ 1 Gbps.
  - Half width ≤ 2048 px plus overlap; link H-sync skew < 10 ByteClk.
  - RGB666/888 and YCbCr 444/422 output, with YCbCr→RGB conversion.
  - I2C address 0x0F/0x1F.
  - Rev-history mentions of `0x8410`, `0x025C`, `0x026C`, `0x5008`/`0x5088` ("not used").
- **Register addresses and values** below come from the stock CV1 firmware: emulated trace and static reads. Names are family-convention labels; the sources are tagged in `tc358870_config_interface.md`, which holds the full per-register tables and the write order.
- **Working point** (stock 90 Hz):
  - 2160×1200 active, hTotal 2240 (HFP 8 / HSW 32 / HBP 40), vTotal 1472 (VFP 50 / VSW 2 / VBP 220).
  - Pixel clock 296.7552 MHz, refclk 40 MHz.

### Safety classes
| Class | Meaning |
|---|---|
| **S: Safe** | Documented behaviour or read-only, or the value only changes what the GPU is offered. A bad value is undone by replugging the headset (stock init reruns). |
| **D: Derived** | Computed from the timing by a formula verified against the firmware. Change it only after the formula, the emulator (`tools/emu.py` with `TIMING=`) and a live readback agree. |
| **H: Hardware-validated** | Analog, PHY or panel-vendor settings with no public spec. Keep the stock values unless you measure on a scope or analyser, and test on a spare headset. |

---

## 1. HDMI input timing
| Register | Stock | Purpose | Class |
|---|---|---|---|
| EDID SRAM `0x8C00–0x8CFF`, `0x85E0=1`, `0x85E3/E4 = 0x0100`, `0x85EC=1` | runtime EDID (OVR/Rift) | **This is the only control over input timing.** The bridge does not program HDMI timing; it measures whatever the GPU sends. The EDID's detailed timing descriptor sets what the GPU sends. | **S**, as long as the EDID checksum is valid and the range limits stay sane |
| `0x8544 = 0x10` (HPD_CTL) | chip-driven HPD | Toggle HPD after an EDID change so the GPU re-reads it | S |
| `0x854A = 1` (INIT_END) | n/a | Write it last in the RX setup | S (ordering only) |
| Measured H/V totals / active (RX block, near `0x8580–0x85CF`) | n/a | Read-only. Discover the offsets with the method in `tc358870_diagnostics_strategy.md` §3. | S |
| `0x85C1` frame interval | ≈ 111 at 90 Hz | Read-only, 0.1 ms units | S |
| `0x8520` SYS_STATUS | `& 0x90 == 0x90` | Read-only: sync + HDMI mode | S |

## 2. Pixel clock
- `pclk = hTotal × vTotal × refresh` = 2240 × 1472 × 90 = **296.7552 MHz**.
- Set **only** by the EDID / GPU mode. The bridge has no input clock register.
- Datasheet ceiling: **297 MHz**. Observed working window on CV1: **296.75–298.0 MHz** (`high_refresh_analysis.md`). Above about 298 MHz this unit fails; that is a recorded test, so do not repeat it.
- The RX clock references below are constants for the 40 MHz refclk, not for the pixel clock:

| Register | Stock | Formula | Class |
|---|---|---|---|
| `0x8540/41` SYS_FREQ | `0x0FA0` | refclk / 10 kHz | **H**: must equal the actual crystal |
| `0x8A0C/0D` | `0x0FA0` | same | H |
| `0x8630–32` LOCKDET_REF | `0x061A80` | refclk / 100 | H |
| `0x8670` NCO_F0_MOD | `2` | refclk select | H |

## 3. PLL configuration (DSI TX PLL, per link)
| Register (DSI0 / DSI1) | Stock | Meaning | Class |
|---|---|---|---|
| `0x02AC` / `0x04AC` MIPI_PLL_CNF | `0x70C4` | [7:0]… FBD = `0xC4`. Lane rate = (FBD+1) × 5 Mbps. Upper bits `0x70` are divider / range settings, meaning unknown. | **D** (FBD only); upper bits H |
| `0x02A0` / `0x04A0` MIPI_PLL_CONTROL | `1`, wait 10 ms, `3` | Enable, lock wait, clock out | S if the sequence is kept |
| `0x0108` / `0x0308` CLKEN, `0x010C` / `0x030C` CLKSEL | `1`, `1` | | S (stock values) |

Firmware guard: it asserts a DSI DDR clock of **350–550 MHz**, i.e. a lane rate of 700–1100 Mbps. The datasheet caps it at 1000 Mbps.

## 4. DSI lane count
| Register | Stock | Meaning | Class |
|---|---|---|---|
| `0x0118` / `0x0318` LANE_ENABLE | `0x14` | bit4 = clock lane, low bits = 4 data lanes | **H**: the panels are wired for 4 lanes. Fewer lanes cannot carry 1080×1200 at 90 Hz. |
| `0x0130–0x014C` | see trace | per-lane config / mapping | H |

Check: 4 lanes are needed because per-link payload = `(pclk / 2) × 24 / 4` = **890.3 Mbps per lane**. With 3 lanes it would be 1187 Mbps, above the 1 Gbps limit.

## 5. DSI lane rate
- Required: **≥ 890.3 Mbps** (RGB888, 4 lanes, half of the pixel clock per link) plus HS overhead.
- Configured: FBD `0xC4` gives **985 Mbps**, about 10.6 % above the payload. Byte clock = 985 / 8 = **123.125 MHz**.
- The firmware picks FBD from the panel pixel clock (another table value gives FBD `0xBD` = 950 Mbps).
- Maximum total pixel clock the DSI side could carry: 2 × 4 × 1000 / 24 = **333 MHz**. The HDMI side (297 MHz) is therefore the binding limit, not DSI.
- **Class D.** Rules for changing it:
  - Keep it ≥ the payload + ~5 %.
  - Keep it ≤ 1000 Mbps.
  - Stay inside the 350–550 MHz assert.
  - Recompute §7 whenever it changes.

## 6. Dual-link synchronization
| Register | Stock | Meaning | Class |
|---|---|---|---|
| `0x5000` / `0x5080` STX0/1 control | `0`, `0` | Default split: DSI0 gets the left half, DSI1 the right. Either half can be routed to either link [DS]. | **H** if changed. Swapping L/R or adding overlap must match panel orientation (DCS `36 02`). |
| `0x500C` / `0x508C` | `0x8000`, `0` | per-link option (bit15 on link 0) | H |
| `0x5008` / `0x5088` | `0x0CA8` | datasheet: "not used" | S (harmless) |
| `0x0500` CMD_SEL | `0x000C` | DCS commands broadcast to both links. Panel init stays identical. | S |
| Per-link registers | identical values at `+0x200` | Both links must use the same PLL and timing values | D |

Synchronization itself has **no register**. Both links are line-locked off one HDMI stream; the datasheet gives skew < 10 ByteClk. Keep both links' PLL and timing registers identical. Verify by measuring left and right TE skew on a scope.

## 7. Output (DSI) timing
Horizontal values are in **byte clocks**, `bc = lane_rate / 8`. Vertical timing is **not programmed**; it passes through line by line from HDMI.

| Register (DSI0 / DSI1) | Stock | Formula | Computed for stock | Class |
|---|---|---|---|---|
| `0x0170` / `0x0370` line period | `0x39F` = 927 | `hTotal × bc / pclk` | 929.4 | **D** |
| `0x018C` / `0x038C` HSW | `0x0E` = 14 | `ceil(HSW_px × bc / pclk)` | 13.28 → 14 ✓ | D |
| `0x0190` / `0x0390` HBP | `0x11` = 17 | `ceil(HBP_px × bc / pclk)` | 16.60 → 17 ✓ | D |
| `0x0150`, `0x0154`, `0x0158`, `0x0168`, `0x017C`, `0x01C0` | `0x160`, `1`, `0xC8`, `0x2A`, `1`, `0x15` | Video-mode parameters. The emulation diffs show they do **not** change with timing. | H |
| `0x0120` LINE_INIT_COUNT | `0x1388` | | H |
| `0x0254–0x027C` D-PHY timing (LPTX, TCLK/THS header, trail, wake-up, HSTXVREG, BTA) | see interface doc §2.5 | D-PHY spec timings in byte clocks. They depend on the lane rate. | **H**: verify on a D-PHY-capable scope |

The line-period mismatch: 927 versus 929.4 matches a pixel clock of 297.52 MHz. The output line is therefore slightly shorter than the input line. That is why only a narrow pixel-clock window (296.75–298 MHz) works. When you derive a new value, compute it from the **actual** pclk and round to the nearest value, then check stability on hardware.

## 8. Video format
| Item | Stock | Where | Class |
|---|---|---|---|
| HDMI input | RGB 4:4:4, 8 bpc. The EDID declares the supported formats. | EDID CEA block | S |
| Colour conversion | none (RGB in, RGB out) | YCbCr→RGB is supported [DS]; the CV1 does not use it, and the register is not identified | n/a |
| DSI pixel format | RGB888, 24 bpp. That implies the 890 Mbps payload and fits the 4-lane budget. | Likely in `0x0110` MODECONF / `0x0150–0x0168`. Exact field unknown. | H |
| Panel pixel format / geometry | 1080 × 1200 per panel, pentile subpixel handling | DCS `F2` (geometry) and `B2 00 0E 04 B0` (vendor) in panel init | H |

## 9. Panel activation
Order and dependencies, all from the firmware:

| Step | Write | Class |
|---|---|---|
| 1 | Panel reset PC0 = 1, then `0x011C` / `0x031C` = 1 (start DSI links) | S (sequence) |
| 2 | `0x0110` / `0x0310` = 6, `0x0500` = `0x000C` (broadcast) | S |
| 3 | Splitter `0x50xx`, then `0x0004 = 7` (ConfCtl0: video buffer on), `0x0006 = 0` | S (stock values) |
| 4 | Poll `0x8520` until `& 0x90 == 0x90` | S (read) |
| 5 | DCS read `0xDB` gives the panel ID, which selects the descriptor | S (read) |
| 6 | DCS `F0`/`F1 5A5A` unlock, vendor block `B2 B9 C1 F4 36 B8 C6 F2 CA F7` | **H**: Samsung-style level-2 registers. They set the OLED drive, gamma and voltages. Wrong values can stress the panel. |
| 7 | DCS `11` sleep-out, then 120 ms | S (standard MIPI DCS) |
| 8 | Unlock, `B6` read-modify-write, `CB`, `F7 01`, `35 01` (TE on), lock `A5A5` | H (vendor); `35` is S |
| 9 | 20 ms, then DCS `29` display on | S (standard DCS) |

Standard MIPI DCS commands (`11`, `29`, `28`, `10`, `35`, `36`, `0A`, `0E`, `05`) are **S**. Everything behind the `F0`/`F1`/`FC` unlock is **H**.

---

## 10. Summary: safe vs needs validation
| Safe to change through documented interfaces (S) | Derive by formula + emulate + read back (D) | Hardware-specific validation required (H) |
|---|---|---|
| EDID contents (timing, range limits) | DSI PLL FBD (lane rate) | HDMI PHY/EQ `0x8410/8413/84F0/84F4` |
| HPD toggle, INIT_END order | Line period `0x0170` | Refclk constants `0x8540/8A0C/8630/8670` |
| All status reads (`0x8520`, `0x85C1`, interrupt status) | HSW / HBP `0x018C/0x0190` | D-PHY timing `0x0254–0x027C` |
| Interrupt masks / clears | Identical per-link copies (+0x200) | Lane enable / mapping `0x0118`, `0x0130–0x014C` |
| CMD_SEL broadcast, ConfCtl0 output enable | | Splitter routing / overlap `0x5000/0x500C` |
| Standard DCS (sleep, display on/off, TE, read status) | | Panel vendor DCS (level-2 unlock block) |
| | | SysCtl resets `0x0002`: always replay the full sequence afterwards |

**Validation path for D and H changes:**
1. Emulate the change and diff the write log.
2. Apply it live through HID report 0x17. Read it back, then read `0x8520` again.
3. Check TE period and L/R skew on a scope.
4. Only then consider a firmware patch, with the header CRC-32 recomputed and the original image backed up.
