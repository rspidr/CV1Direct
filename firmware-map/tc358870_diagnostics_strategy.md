# Display-path diagnostic framework: STM32F072VB + TC358870XBG (CV1 HMD)

This builds on `tc358870_config_interface.md`, which covers the register groups, report 0x17 and the init order. The same tags are used here:

| Tag | Meaning |
|---|---|
| [FW] | Seen in the CV1 firmware. |
| [DS] | Public datasheet. |
| [743] | Taken by analogy from the TC358743 chip; unverified on the TC358870. |
| [?] | Must be confirmed with the discovery step in §3. |

## 1. Architecture: three layers, cheapest first

| Layer | What it gives | Firmware change | Risk |
|---|---|---|---|
| **L1 Host poller** | Reads bridge registers over the stock HID report 0x17 (§1.4 of the interface document). Covers config readback, lock and status bits, frame interval and error flags. | none | none (reads only) |
| **L2 External instruments** | Ground truth for the clocks, lane rate, sync jitter and the actual I2C traffic | none | none (passive probing) |
| **L3 On-chip diag module** | Per-frame timestamps, interrupt-driven error counters and history buffers, using STM32 timers, EXTI and DMA | patch the STM32 app | medium (CRC-32 header, keep the original image) |

Build L1 + L2 first. L3 is only needed for per-frame resolution or for events shorter than the host poll period.

## 2. Metric map: source, method, accuracy

| Metric | Bridge register / source | STM32 peripheral (L3) | External ground truth (L2) | Notes |
|---|---|---|---|---|
| **HDMI pixel clock** | Derived: `H_TOTAL × V_TOTAL × fps` from the RX measurement registers (§3) [743/?]. `SYS_STATUS 0x8520` bit1 TMDS, bit2 PHY_PLL [743] | none directly. 297 MHz exceeds every STM32F0 timer input. | Frequency counter or ≥1 GHz scope on the TMDS clock pair, using a differential probe at an HDMI breakout. An HDMI protocol analyser also gives the full timing. | The register-derived value is only as good as fps. Use the timer-measured frame period from L3 rather than `0x85C1` (0.1 ms LSB is about ±0.9 % at 90 Hz). |
| **DSI lane rate** | Configured: `0x02AC`/`0x04AC` FBD gives `(FBD+1) × 5 Mbps` (stock 0xC4 = 985 Mbps) [FW]. Readback proves configuration only. | none | ≥2.5 GHz scope with D-PHY-capable probes on the clock lane. Expect a DDR clock of rate/2 = 492.5 MHz. A MIPI D-PHY/DSI analyser decodes HS bursts and LP transitions. | The panel connector is tiny. Probe at test points or at an interposer flex. |
| **PLL lock** | HDMI side: `0x8520` bit2 PHY_PLL, bit3 PHY_SCDT [743]. DSI side: `0x02A0`/`0x04A0` = 3 means enabled [FW]; no confirmed lock bit [?]. | none | Clock lane present and stable on the scope | Treat "TX enabled + panel answers DCS read" as the functional DSI-lock proxy. |
| **H/V timing** | RX measured H/V totals, active and sync widths [743/?]. DSI line programming `0x0170` (line period), `0x018C` HSW, `0x0190` HBP [FW]. | none | HDMI analyser | Expected at 90 Hz: hTotal 2240 (2160 + 8/32/40), vTotal 1472 (1200 + 50/2/220). |
| **Active resolution** | RX DE width/height [743/?]. Splitter `0x5000–0x508C`. Panel `F2` = 1080×1200 [FW]. | none | HDMI analyser; GPU-side mode readout | Expect 2160×1200 in and 2 × 1080×1200 out. |
| **Frame sync** | `0x8520` bit7 S_SYNC [743]; `MISC_INT 0x850B` bit1 SYNC_CHG [743] | **TIM2 (32-bit) input capture** on the panel TE line (the firmware enables TE with DCS `35 01` [FW]) or on any VSYNC test point. **EXTI** on the bridge INT pin. | Scope or logic analyser on TE / INT; second channel on the other panel's TE to measure L/R skew | Which STM32 pins TE and INT reach is not traced. This needs the schematic or continuity checks. |
| **Refresh rate** | `0x85C1` frame interval ≈ 10000/Hz [FW]; firmware classes 60–110 [FW] | TIM2 capture: period = Δticks / 48 MHz. At 90 Hz that is 533 333 ticks, a 21 ns LSB. | Frequency counter on TE | The 48 MHz reference is HSE 16 MHz × 3, so accuracy equals the crystal ppm. Verify by driving MCO (PA8) to a counter if PA8 is free. |
| **Display errors** | HDMI: `HDMI_INT0 0x8500` bit0 PHYERR, `ERR_INT 0x8507`, `CLK_INT 0x8503` (pixel/TMDS clock changed), `SYS_INT 0x8502` (DVI/HDMI change) [743]. Top-level `IntStatus 0x0014` [FW/743]. Panel: DCS `0x0A` (power mode: bit4 sleep-out, bit2 display-on), `0x0E` (signal mode), `0x05` (DSI error count), read via the bridge [MIPI DCS]. Firmware: `UH2D mipi_read error.N`, I2C NACK/timeout. | EXTI on INT, then read and clear the INT registers. Counters live in RAM. | Logic analyser on I2C2 for NACKs; scope on HPD | Clear the W1C status registers after each read. Otherwise you count the same event every poll. |

## 3. Discovering the RX timing-measurement registers (one-time)
The 870 moves at least one 743 register: the frame interval is at `0x85C1`, versus 743 FV_CNT at `0x85A1`. Do not trust 743 offsets for the H/V counters. Find them like this:
1. With the stock 90 Hz mode running, dump `0x8580–0x85DF` bytewise over report 0x17. Do this with reads only.
2. Search the dump for these 16-bit little-endian values:

   | Field | Value |
   |---|---|
   | 2160 | `0x0870` |
   | 1200 | `0x04B0` |
   | 2240 | `0x08C0` |
   | 1472 | `0x05C0` |
   | 32 | `0x20` |
   | 2 | `0x02` |

   743 has DE_WIDTH_H at `0x8582`, DE_WIDTH_V at `0x8588`, H_SIZE at `0x858A` and V_SIZE at `0x858C`, if they match.
3. Change one GPU timing parameter, such as front porch or refresh, while staying inside the safe clock window. Dump again. Only the matching field should move.
4. Record the confirmed map in the interface document.

## 4. L1: host poller (no firmware change)
- Transport: HID SET/GET feature report 0x17.
  - Flags byte: bit7 = read, bit6 = 0 (raw bridge register), bits5:0 = length.
  - Address: u16 LE at bytes 4–5.
- After each SET, poll GET until flag bit7 = done. The display task services the mailbox, so latency depends on that task's loop period. Measure it.
- Poll set (one cycle):

  | Group | Registers |
  |---|---|
  | Identity and output state | `0x0000` ChipID, `0x0004` ConfCtl0 |
  | Lock state | `0x8520` SYS_STATUS |
  | Refresh | `0x85C1` frame interval |
  | HDMI interrupt status | `0x8500–0x850B` (read, then clear) |
  | Configured link rate and DSI timing | `0x02AC/04AC`, `0x0170/0370`, `0x018C`, `0x0190` |
  | RX timing block | the addresses found in §3 |
- Output: one CSV row per cycle with a host timestamp. Raise an alarm on any change of `0x8520`, on frame-interval drift beyond ±1, or on any non-zero error status.
- Panel health: every few seconds, issue a panel read (flags bit6 = 1, bit7 = 1) of DCS `0x0A` and `0x05`.
- Caveats:
  - The Oculus runtime may hold the HID device. Stop OVRService or open the device shared.
  - Do not mix in writes. L1 stays read-only.

## 5. L2: external measurement setup
| Instrument | Probe point | Purpose |
|---|---|---|
| Logic analyser, ≥ 24 MHz sample rate, sigrok I2C decoder | STM32 PB10/PB11 (I2C2) | Records the bridge init and runtime traffic exactly as the firmware sends it. Cross-checks the emulated trace and catches NACKs and retries. Add channels for bridge INT, panel TE ×2, HPD and PC0. |
| Oscilloscope ≥ 200 MHz, 4 ch | TE left/right, INT, HPD | Frame period, L/R skew (datasheet: < 10 ByteClk at the bridge), and the hot-plug and re-init sequence. |
| Frequency counter | TE, or TMDS clock via a differential probe | Refresh to ppm; pixel clock directly |
| HDMI analyser / pass-through timing reader | Between GPU and HMD cable | Exact source timing: pixel clock, totals, porches |
| ≥ 2.5 GHz scope + D-PHY probes, or a DSI protocol analyser | Panel flex / interposer | Lane rate, HS/LP timing, DCS traffic. Only needed if DSI errors are suspected. |
| Bench supply with current readout, or a shunt + scope | HMD 5 V input; rails if accessible | Power-sequence correlation for these rails: PC13, PE3, PE4, PF3, PA1 [FW] |

Sync everything to one trigger. TE rising edge works, or the I2C write of `0x0004 = 7` (output enable) for bring-up captures.

## 6. L3: on-chip diag module (only if patching)
Use the STM32F072 resources the stock firmware leaves idle. Check the existing RCC enables and pin map first: the free timers and pins are **not yet confirmed**.

| Function | Peripheral | Detail |
|---|---|---|
| Frame period / jitter | TIM2 CH*x* input capture (32-bit, 48 MHz, no prescaler) on TE or VSYNC | ISR stores the delta into a 64-entry ring. Keep min/max/mean. A missed frame shows as a period > 1.5× nominal. |
| L/R skew | TIM2 second channel on the other TE | skew = capture B − capture A |
| Bridge events | EXTI on the INT pin | Sets a flag. A diag task then reads and clears the interrupt registers through the existing `tc_read` / `tc_write` (`0x080124E0` / `0x08012508`), which takes the I2C mutex. Never touch I2C from the ISR. |
| Status snapshot | New RTOS task via `os_task_add`, low priority, 10 Hz | Reads the §4 poll set into a struct with a sequence number |
| Export | New GET feature report ID (unused IDs: 0x04, 0x0B, 0x1C [FW]) | Returns the struct plus the timer statistics |
| Reference check | MCO on PA8 = SYSCLK/x, if the pin is free | Measure with the counter to calibrate the timer ppm |
| Fail-safe | Existing IWDG / assert path | The diag task must not block the display task. Its I2C reads only use the mutex, with timeouts. |

Snapshot record (target ≤ 64 B, fits one report):
```c
struct diag_snap {           // shortcut: fixed layout, no versioning; add a version byte if it grows
    uint16_t seq;
    uint16_t chip_id;        // 0x0000
    uint8_t  sys_status;     // 0x8520
    uint8_t  frame_int;      // 0x85C1 (0.1 ms)
    uint8_t  hdmi_int[12];   // 0x8500-0x850B, cleared after read
    uint16_t h_total, v_total, h_act, v_act;  // §3-discovered addrs
    uint16_t pll_cnf[2];     // 0x02AC, 0x04AC
    uint16_t line_per[2];    // 0x0170, 0x0370
    uint32_t te_period_min, te_period_max, te_period_avg; // TIM2 ticks @48 MHz
    int32_t  lr_skew_ticks;
    uint16_t err_mipi_read, err_i2c_nack, missed_frames;
};
```

Patch rules:
- Put the new code in free flash after the image. Hook it in by adding one `os_task_add` call and one switch-table case.
- Recompute the header CRC-32 (zlib, over bytes 0x20…EOF, stored at offset 0x08).
- Validate in `tools/emu.py` before flashing.
- Never write the bootloader region.

## 7. Health thresholds (initial)
| Check | Pass |
|---|---|
| ChipID | `0x4700` |
| `0x8520 & 0x90` | `0x90` steady |
| Frame interval `0x85C1` | 110–112 at 90 Hz |
| TE period | 11.111 ms ± 0.1 %, jitter < 1 µs |
| L/R TE skew | < 1 line (≈ 7.5 µs at 90 Hz) |
| DSI lane rate (configured) | within the firmware assert, DSI clock 350–550 MHz |
| HDMI error status | zero after the initial lock |
| Panel DCS 0x0A | bits 4 and 2 set (sleep-out, display-on) |
| Pixel clock | inside the measured working window 296.75–298.0 MHz |
