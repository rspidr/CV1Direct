# TC358870XBG configuration interface and dual-panel init sequence (CV1 HMD)

Sources, and how much to trust each:

| Tag | Source |
|---|---|
| **[DS]** | Toshiba TC358870XBG public datasheet, Rev 1.53 (2017-10-25). This is the 21-page summary. It has **no register map**; Toshiba gives the full register spec only under NDA. |
| **[FW]** | Observed in the CV1 HMD firmware `CV1_HMD_Main_Application.2018-06-27_392eb91495.bin`, either by static disassembly or by Unicorn emulation (`tools/emu.py`). The value and the order of writes are facts. |
| **[743]** | Name or bit layout taken from the mainline Linux `tc358743_regs.h` (sister HDMI-RX core). Applied by analogy, **not verified on the TC358870**. |
| **[840?]** | Name guessed from the TC358840 CSI-TX / D-PHY family convention. Weakest tier. |

Anything not tagged [DS] or [FW] is inference. Treat register *names* as labels and register *values* as facts.

---

## 1. How the STM32F072VB talks to the bridge

### 1.1 Physical link
| Item | Value | Tag |
|---|---|---|
| Bus | STM32 I2C2, SCL=PB10, SDA=PB11 (AF1, open-drain) | FW |
| Speed | 400 kHz Fast mode: `I2C2->TIMINGR = 0x50330309` with a 48 MHz PCLK | FW |
| Chip limits | 100 kHz / 400 kHz / 2 MHz "ultrafast" slave | DS |
| 7-bit address | `0x0F` (the 8-bit write address is `0x1E`) | FW |
| Address strap | The INT pin is sampled while RESETN is low. Pull-down gives 0x0F, pull-up gives 0x1F. After reset the pin becomes the INT output. | DS |
| Bridge refclk | 40 MHz. The firmware programs `SYS_FREQ = 0x0FA0` (4000 × 10 kHz). The allowed range is 40–50 MHz. | FW, DS |
| Supplies | VDDC11 1.1 V core; VDDIO18 1.8 V (or 3.3 V); VDDIO33 3.3 V; VDD33_HDMI 3.3 V; VDD11_HDMI 1.1 V; VDD12_MIPI0/1 1.2 V | DS |

### 1.2 Transaction format [FW]
- **Write:** `S | 0x1E | ADDR[15:8] | ADDR[7:0] | D0 | D1 | … | P`.
  - The register address is 16-bit, big-endian.
  - Data is little-endian.
  - The length is 1, 2 or 4 bytes. It must match the register width; the firmware asserts `len ≤ 4`.
- **Read:** `S | 0x1E | ADDR_H | ADDR_L | Sr | 0x1F | D0 … Dn-1 | P`. This is a write of the address followed by a repeated-start read, little-endian.
- 0x84xx–0x8Cxx (HDMI-RX) registers are 8-bit. Multi-byte fields there span consecutive addresses, e.g. `0x8540/41`, `0x8630–32`. 0x0000–0x5FFF registers are 16- or 32-bit.
- The EDID RAM at `0x8C00` is written in bulk with auto-increment.

### 1.3 Firmware call chain [FW]
| Function | Address | Notes |
|---|---|---|
| `tc_write(reg, len, val)` | `0x08012508` | Takes the I2C2 mutex, then calls `i2c_write 0x08017A98`, which calls the low-level master `0x08017678`. |
| `tc_read(reg, len, *out)` | `0x080124E0` | Calls `0x08017AA4`. |
| mutex lock / unlock | `0x08017A70` / `0x08017A84` | Lock table at `0x20001C90`. The display task (T2 `EBD0`) owns the bus in normal running. |
| `dsi_write(mode, buf, len)` | `0x080126F4` | mode 1 = DCS/generic long; mode 2 = DCS short. Pushes words into `DCSCMD_Q 0x0504`. |
| DSI enqueue helper | `0x08012568` | Polls `0x0502` bit 1 (queue busy) before every push. |
| `mipi_read` / panel ID | `0x08012808` | DCS 0xDB read through the bridge. Errors produce `UH2D mipi_read error.1/2/3`. |
| ChipID check | in bring-up | `tc_read(0x0000)` must return `0x4700`; otherwise bring-up aborts. |

### 1.4 Host-side register access (already in stock firmware) [FW]
The firmware exposes raw bridge access as **HID feature report 0x17**. The handlers are labelled by the strings "UH2D Raw set/get/read" and "UH2D Panel set/get/read".

**SET_FEATURE 0x17** is handled by case `0x08010050` inside dispatcher `0x0800FACC`.

| Byte | Meaning |
|---|---|
| 0 | `0x17` |
| 1–2 | command / sequence ID (u16 LE), echoed back |
| 3 | flags. bit7 = 1 means read request, 0 means write. bit6 = 1 means panel (DCS via DSI), 0 means raw TC358870 register. bits5:0 = length. Raw length must be ≤ 4. |
| 4–5 | raw: register address, u16 LE. panel: byte 4 = DCS command. |
| 6… | write data, `length` bytes |

The four request types go to these handlers:
- raw write: `0x0800E8A4`
- raw read request: `0x0800E8E0`
- panel write: `0x0800E970`
- panel read request: `0x0800E9B0`

The handlers do **not** touch I2C. Each one copies the request into a mailbox at `0x20001238` (`+0x24` reg, `+0x28` data, `+0x2C` len) and sets a pending flag. The display task then services the mailbox at `0x0800F2B8`:
- `tc_write(reg, len, data)` for a raw write.
- `tc_read(...)` into `+0x28` for a raw read.
- `0x08012A60` / `0x08012AA0` for panel requests.

The task does this between its own register accesses, so host writes are serialised with the firmware's I2C traffic.

**GET_FEATURE 0x17** is handled by case `0x0800F774` inside dispatcher `0x0800F560`. It returns the same header. Flag bit7 = 1 means the queued read is done. Read data starts at report offset 6 (`+0x7A` in the report buffer).

A text console ("TAC", strings `ERROR: TAC receive buffer overflow` / `command formatting incorrect`, processor `0x080104FC`) feeds the same SET/GET dispatchers as hex-encoded reports. The callback table at `0x08011218/0x08011220` registers both dispatchers for USB. Which UART pins carry the console is not traced.

**Consequence:** you can read and write any bridge register live over USB without reflashing the STM32. That is the safest validation path (§5).

---

## 2. Register groups

### 2.1 System / global
| Addr | Name | Width | CV1 value | Meaning | Tag |
|---|---|---|---|---|---|
| 0x0000 | ChipID | 16 | read `0x4700` | [15:8] chip ID 0x47, [7:0] rev 0x00 | FW / 743 layout |
| 0x0002 | SysCtl | 16 | `0x7F00`, `0x7E00`, `0x4800` | Upper byte holds block soft-resets. Set to assert, clear to release. bit0 = sleep. Per-bit mapping on the 870 is unknown. | FW / 743 pattern |
| 0x0004 | ConfCtl0 | 16 | `4` during setup, `7` to run | bit2 AUTOINDEX (I2C auto-increment), bit1 ABUFEN, bit0 VBUFEN (video buffer enable = **output on**) | FW / 743 |
| 0x0006 | ConfCtl1 | 16 | `8` in setup, `0` to run | Unknown. bit3 is held while the DSI side is configured. | FW |
| 0x0014 | IntStatus | 16 | write `0x0FBF` (W1C) | Top-level interrupt status: HDMI_INT 0x200, SYS_INT 0x20 | FW / 743 |
| 0x0016 | IntMask | 16 | `0x0DFF` | 1 = masked. `0x0DFF` leaves bit9 (HDMI) and bits 12+ unmasked. | FW / 743 |

### 2.2 HDMI receiver
| Addr | Name | CV1 value | Meaning | Tag |
|---|---|---|---|---|
| 0x8410 | (PHY ctl) | `0x02` | HDMI PHY. The datasheet errata confirms the address. | DS addr, FW val |
| 0x8413 | (PHY ctl) | `0x3F` | HDMI PHY | FW |
| 0x84F0 | (PHY/EQ) | `0x31` | HDMI PHY equaliser / termination (guess) | FW |
| 0x84F4 | (PHY) | `0x01` | | FW |
| 0x8540/41 | SYS_FREQ | `0x0FA0` | refclk / 10 kHz = 40 MHz. **Must be exact**: the frame-interval counter and lock detect depend on it. | FW / 743 |
| 0x8544 | HPD_CTL | `0x10` | HPD_CTL0: the chip drives HPDO itself from 5 V detect | FW / 743 |
| 0x854A | INIT_END | `0x01` | Write last. It tells the HDMI core that configuration is complete. | FW / 743 |
| 0x8600 | FORCE_MUTE | `0x11` | Audio mute forced (no audio path on CV1) | FW / 743 |
| 0x8607 | FS_MUTE | `0xFF` | Mute at all audio sample rates | FW / 743 |
| 0x8630–32 | LOCKDET_REF | `0x80, 0x061A` | `0x061A80` = 400000 = refclk/100 | FW / 743 formula |
| 0x8652 | SDO_MODE1 | `0x70` | I2S word length (unused) | FW / 743 |
| 0x8670 | NCO_F0_MOD | `0x02` | Audio NCO reference select. 743 defines only 0 (42 MHz) and 1 (27 MHz); value 2 is presumably 40 MHz on the 870. | FW |
| 0x8671/75/80 | NCO / audio | `0` | | FW |
| 0x8A00/01/02/08 | (870-specific) | `02, 12, 42, 30` | Probably 4K/297 MHz RX path or colour-converter setup. Not in 743. | FW |
| 0x8A0C/0D | (870-specific) | `0x0FA0` | A second refclk-frequency field for this block | FW |

### 2.3 EDID
| Addr | CV1 value | Meaning | Tag |
|---|---|---|---|
| 0x85E0 | `1` | EDID mode: internal SRAM served on DDC | FW |
| 0x85E3/E4 | `0`, `1` | EDID length = 0x0100 (256 B: base block + one CEA block) | FW |
| 0x8C00–0x8CFF | runtime EDID | Vendor "OVR" (0xD23E), product 0x0004, name "Rift". 1 KB SRAM is present. | FW, DS |
| 0x85EC | `1` | EDID enable / DDC on | FW |

Write the EDID before HPD (0x8544) and INIT_END (0x854A), so the GPU never reads a half-written EDID.

### 2.4 Interrupt and status (timing detection)
| Addr | Name | Use | Tag |
|---|---|---|---|
| 0x8500–0x850B | HDMI_INT0, HDMI_INT1, SYS_INT, CLK_INT, …, MISC_INT | W1C status | 743 |
| 0x8512 | SYS_INTM | `0xFF` at RX init; `0xFD` later (unmasks bit1 TMDS) | FW / 743 |
| 0x8513 | CLK_INTM | `0xFF`, then `0xFE` (unmasks bit0 TMDS clock change) | FW / 743 |
| 0x851B | MISC_INTM | `0xFF`, then `0xFD` (unmasks bit1 SYNC_CHG) | FW / 743 |
| **0x8520** | SYS_STATUS | **Main validation register.** bit7 S_SYNC, bit4 S_HDMI, bit3 PHY_SCDT, bit2 PHY_PLL, bit1 TMDS, bit0 DDC5V. The firmware requires `(v & 0x90) == 0x90` (sync locked and HDMI mode) before panel init. | FW / 743 |
| **0x85C1** | frame interval | ≈ 10000 / Hz, in 0.1 ms units. The display task classifies the refresh rate from it (90 Hz reads 110–112). 743 has FV_CNT at 0x85A1/A2; on the 870 the firmware reads 0x85C1. | FW |

Refresh classes in task `0x0800F12C`:

| 0x85C1 value | Class (Hz) |
|---|---|
| 89–91 | 110 |
| 94–96 | 105 |
| 99–101 | 100 |
| 103–105 | 96 |
| 110–112 | 90 |
| 121–123 | 82 |
| 132–134 | 75 |
| 165–167 | 60 |

The firmware does **not** read H/V totals from the RX to program the DSI side. DSI timing comes from the panel table (§3).

### 2.5 DSI TX + PLL (link 0 at 0x01xx/0x02xx; link 1 = same offsets + 0x200)
| Addr (DSI0) | Name | CV1 value | Meaning | Tag |
|---|---|---|---|---|
| 0x0108 | DSITX_CLKEN | `1` | Clock enable for the TX block | FW / 840? |
| 0x02AC | MIPI_PLL_CNF | `0x70C4` | Feedback divider FBD = 0xC4. Lane rate = (FBD+1) × 5 Mbps = **985 Mbps**. The firmware picks FBD from the panel pixel clock and asserts DSI clock 350–550 MHz. | FW |
| 0x02A0 | MIPI_PLL_CONTROL | `1`, wait 10 ms, `3` | bit0 PLL enable; after lock, bit1 clock enable | FW / 840? |
| 0x010C | DSITX_CLKSEL | `1` | | FW |
| 0x0110 | MODECONF | `0x16`, later `0x06` | Video-mode configuration. Bit4 is cleared after command-mode panel init. | FW |
| 0x0118 | LANE_ENABLE | `0x14` | bit4 clock lane, [2:0] = 4 data lanes | FW / 840? |
| 0x0120 | LINE_INIT_COUNT | `0x1388` | 5000 | FW |
| 0x0128 | (HSTX timeout / ctl) | `0x007F0101` | | FW |
| 0x0130–0x014C | lane mapping / per-lane cfg | see trace | | FW |
| 0x0150 / 0x0154 / 0x0158 / 0x0168 | video-mode params | `0x160`, `1`, `0xC8`, `0x2A` | | FW |
| **0x0170** | line period | `0x39F` (927) | DSI line time in byte clocks, computed from the panel hTotal and pixel clock. **Timing-critical.** | FW (emu diff) |
| 0x017C | | `1` | | FW |
| **0x018C** | HSW | `0x0E` | H sync width in byte clocks | FW (emu diff) |
| **0x0190** | HBP | `0x11` | H back porch in byte clocks | FW (emu diff) |
| 0x01C0 | | `0x15` | | FW |
| 0x0254 | LPTXTIMECNT | `0x05` | D-PHY LP timing. These carry the 0x025C / 0x026C datasheet errata. | FW / 840? |
| 0x0258 | TCLK_HEADERCNT | `0x00230205` | | FW / 840? |
| 0x025C | TCLK_TRAILCNT | `0x000C0007` | | FW / 840? |
| 0x0260 | THS_HEADERCNT | `0x00120006` | | FW / 840? |
| 0x0264 | TWAKEUP | `0x5D00` | | FW / 840? |
| 0x0268 | TCLK_POSTCNT | `0x0E` | | FW / 840? |
| 0x026C | THS_TRAILCNT | `0x000C0008` | | FW / 840? |
| 0x0270 | HSTXVREGCNT | `0x20` | | FW / 840? |
| 0x0274 | HSTXVREGEN | `0x1F` | Regulator enable for clock + 4 data lanes | FW / 840? |
| 0x0278 | BTA count | `0x00040003` | | FW / 840? |
| 0x027C | TXOPTION | `0x02` | | FW / 840? |
| 0x011C | DSITX_START | `1` | Starts the link. Written after the panel is out of reset. | FW |

Vertical timing is **not programmed** on the DSI side. Vertical timing passes through from HDMI line by line. [FW]

### 2.6 DSI command path (panel control through the bridge)
| Addr | Name | Use | Tag |
|---|---|---|---|
| 0x0500 | CMD_SEL | `0x000C` broadcasts every command to DSI0 **and** DSI1. That gives both panels identical init. | FW |
| 0x0502 | queue status | bit1 = busy. Poll until clear before each push. | FW |
| 0x0504 | DCSCMD_Q | Write header, then payload words. The firmware handles both short and long writes. | FW |

### 2.7 Splitter / dual-link
| Addr | CV1 value | Meaning | Tag |
|---|---|---|---|
| 0x5000 | `0` | STX0 control: default split. DSI0 gets the left half of each HDMI line, DSI1 the right half. | FW, DS behaviour |
| 0x5008 | `0x0CA8` | The datasheet (rev 1.1) says this register is "not used". The firmware writes it anyway. Harmless. | DS, FW |
| 0x500C | `0x8000` | STX0 option (bit15) | FW |
| 0x5080 / 0x5088 / 0x508C | `0`, `0x0CA8`, `0` | STX1 equivalents | FW |

Datasheet facts:
- Each half is ≤ 2048 px plus optional overlap, and the halves may differ in width.
- Either half can be routed to either link.
- DSI0 and DSI1 H-sync skew is **< 10 ByteClk**. The links are line-locked; there is no frame-level sync register to manage.
- The CV1 uses 2160 total: 1080 + 1080.

---

## 3. Dual-panel init sequence (CV1 order, from emulated `FUN_0800E24C` + static HDMI-RX block)

The full emulated write log is in `tc358870_dsi_init_trace.txt`.

**A. Power and reset** [FW]
1. Rails on in order: PC13, PE3, PE4, PF3, PA1, with 5 ms between steps. Power-off is the reverse.
2. Release the bridge from reset. The INT strap must be valid while RESETN is low [DS].
3. `tc_read(0x0000)` must return `0x4700`. Abort otherwise.

**B. HDMI receiver** (ConfCtl0 = 4 so I2C auto-increments)
4. SysCtl `0x7F00`, then `0x7E00`: pulse the block resets.
5. PHY: `8410=02`, `8413=3F`, `84F0=31`, `84F4=01`.
6. Clocks: `8540=0FA0`, `8630=80`, `8631=061A`, `8670=02`, `8A0C=0FA0`.
7. Mask all HDMI interrupts: `8512…851B = FF`.
8. EDID: `85E0=1`, `85E4=1`, `85E3=0`, bulk-write 256 B at `8C00`, then `85EC=1`.
9. Misc: `002C=0`, `002E=0`, `8600=11`, `8607=FF`, `8652=70`, `8671=8675=8680=0`, `8A00=02`, `8A01=12`, `8A02=42`, `8A08=30`.
10. `8544=10`: HPD under chip control. The GPU now sees the EDID and starts TMDS.
11. `854A=1`: INIT_END.
12. ConfCtl0 = 4, ConfCtl1 = 0.

**C. DSI transmitters** (`FUN_0800E24C`)
13. SysCtl `0x7E00`, wait 50 ms, `0x4800`, wait 50 ms. ConfCtl1 = 8.
14. `0014=0FBF` (clear), `0016=0DFF`, `8512=FD`, `8513=FE`, `851B=FD`.
15. For link 0 at +0x000, then link 1 at +0x200:
    1. `0108=1`, `02AC=70C4`, `02A0=1`, wait 10 ms, `02A0=3`.
    2. `010C=1`, `0110=16`, `0118=14`, `0120=1388`, `0128=007F0101`, lane config `0130–014C`.
    3. Video params `0150=160`, `0154=1`, `0158=C8`, `0168=2A`, `0170=39F`, `017C=1`, `018C=0E`, `0190=11`, `01C0=15`.
    4. D-PHY `0254–027C`.
16. Panel reset PC0 = 1. Then `011C=1` and `031C=1`: start both links.

**D. Panels via DSI command mode**
17. `0500=000C` (broadcast), `0110=0310=06`, ConfCtl1 = 8.
18. Splitter: `5000=0`, `5008=0CA8`, `500C=8000`, `5080=0`, `5088=0CA8`, `508C=0`.
19. `0004=7`, `0006=0`: video buffer on, output running.
20. Poll `0x8520` until `& 0x90 == 0x90`.
21. Read panel ID (DCS 0xDB), pick the descriptor, run `g_panel->init`:
    1. `F0/F1 5A5A` unlock.
    2. `B2 00 0E 04 B0`, `B9`, `C1`, `F4`, `36 02`, `B8`, `C6`, `F2` (1080×1200), `CA`, `F7 01`.
    3. `11` sleep-out, wait 120 ms.
    4. Unlock F0/F1/FC, then `B6` read-modify-write, `CB`, `F7 01`, `35 01` (TE on).
    5. Lock `A5A5`, wait 20 ms, then **`29` display on**.

**Display activation** is therefore three things, in order:
1. ConfCtl0 VBUFEN = 1 (`0x0004=7`).
2. HDMI sync locked (`0x8520 & 0x90`).
3. Panel DCS `0x11` (sleep-out), then after the wait DCS `0x29` (display on).

The display task re-runs C–D when the refresh class changes or sync is lost (SYNC_CHG / TMDS interrupts unmasked in step 14).

---

## 4. Hardware vs firmware-tunable (summary)
| Fixed by silicon [DS] | Tunable over I2C [FW] |
|---|---|
| HDMI-RX ≤ 297 MHz TMDS / pixel clock | DSI PLL FBD (`0x02AC`), within the firmware's 350–550 MHz assert |
| DSI ≤ 1 Gbps/lane, 4 lanes × 2 links | Line period / HSW / HBP (`0x0170 / 0x018C / 0x0190`) |
| Half width ≤ 2048 px; link skew < 10 ByteClk | Splitter widths, overlap, L/R swap (`0x50xx`) |
| EDID SRAM 1 KB | EDID contents (which modes the GPU offers) |
| refclk 40–50 MHz | `SYS_FREQ`, `LOCKDET_REF` (must match the actual crystal) |

---

## 5. Validating configuration changes safely

Ranked from no risk to some risk.

1. **Emulate first (no hardware).** Run `tools/emu.py` with `TIMING="hact,hfp,hsw,hbp,vact,vfp,vsw,vbp,hz,rate"` against `0800E24C`. Diff the `WR` log against `tc358870_dsi_init_trace.txt`. This shows exactly which registers the stock code would derive for a new timing, and whether it trips the PLL or pixel-clock asserts (`0x08012B60`).
2. **Read-only probing on a live headset.** Use GET of report 0x17 with bit7 set and bit6 clear. Read `0x0000` (expect 4700), `0x8520` (expect bits 0x90), `0x85C1` (frame interval), and `0x02AC/0x0170/0x018C/0x0190` (current DSI config). Reads change nothing.
3. **Single-register live writes over report 0x17, not reflashing.**
   - Change one register group at a time.
   - Re-read it, then re-read `0x8520`.
   - Recovery from any bad write is a USB replug or headset power cycle. The rails drop, the bridge resets, and stock firmware re-runs the full init from flash, so a bridge register cannot persist.
   - Do not write SysCtl (`0x0002`) resets or the PLL while the links are running unless you then replay the whole C–D sequence. A half-configured TX can leave the panels unrefreshed (black, not damaged), but avoid holding a static image on the AMOLED for long.
4. **Keep inside the measured envelope.** The pixel clock window is 296.75–298 MHz. 1200 active rows is the maximum. Do not repeat the configurations listed as failed in `cv1-above-90hz-tests` memory / `high_refresh_analysis.md`.
5. **Firmware patches (highest risk).**
   - Keep the original image (md5 `351718c9e0f4f2c59147f8f6e2451316`).
   - The image header at offset 0x08 holds a standard **CRC-32 (zlib) of bytes 0x20…EOF** (stock: `0xBE75529A`). Recompute it after patching or the loader rejects the image.
   - Only patch the application region at 0x0800C000+. The bootloader below it is the DFU recovery path; never write it.
   - A forum report says writes to some display HID reports bricked a Rift. That likely means SPI-flash or bootloader writes, not report 0x17. Still, test report 0x17 writes on a headset you can afford to lose first.

## 6. Open items / not verified
- No public TC358870 register reference exists. All names tagged [743]/[840?] are unconfirmed, and the bit meanings of SysCtl, ConfCtl1, 0x8A0x and 0x0150–0x01C0 are unknown.
- Which STM32 GPIO drives bridge RESETN, as distinct from the panel reset PC0, is not traced.
- The UART pins for the TAC console are not traced.
- Report 0x17 behaviour was decoded statically; it has not been exercised on hardware.
