# Modified display-controller firmware: design and development plan (CV1, STM32F072VB + TC358870)

Built on:
- `CV1_HMD_firmware_map.md`
- `ghidra_function_map.md`
- `tc358870_config_interface.md`
- `tc358870_register_reference.md`
- `tc358870_diagnostics_strategy.md`
- `feasibility_full_rows_above_90hz.md`
- `firmware_acquisition_workflow.md`

## 1. Design decision: patch the stock application, do not rewrite it

| Option | Verdict |
|---|---|
| New firmware from scratch | Rejected. The bridge register map is undocumented, and the panel vendor DCS block, USB/HID, IMU, radio, EEPROM and hub code would all have to be re-implemented. That is a high brick and regression risk, and it fails "preserve original init". |
| **Binary patch of the stock app (chosen)** | Stock init, sync and every other subsystem stay byte-identical. New code lives in the free flash tail and attaches through a few documented hook points. |

Measured budget (stock image `392eb91495`):

| Resource | Free | Basis |
|---|---|---|
| Flash | **4,100 B** (`0x0801EFFC–0x0801FFFF`) | The image ends at `0x0801EFFC`. The app region ends at the 128 KB flash end. The last pages must be checked as erased in a SWD dump. |
| SRAM | **≤ 472 B** (`0x20003E28–0x20003FFF`) | No literal in the image points above `0x20003E28`, which is the bss end used by Reset_Handler. Confirm at runtime that the region is untouched; see M3. |
| CPU / I2C | must not starve the display task | Diagnostic polls use the existing I2C mutex. Target poll rate is 10 Hz. |

These budgets rule out a new RTOS task (stack cost) and large logs. The design uses hooks plus a ring buffer of **≤ 256 B**.

---

## 2. Architecture

```
stock app (unchanged bytes except listed patch sites)
 ├─ task_display 0x0800EBD0 ── stock power seq + HDMI-RX init (kept)
 │     ├─ tc_dsi_init 0x0800E24C (kept) ── uses g_panel->get_timing  ◄── P1: vtable redirect
 │     └─ loop: mailbox service @0x0800F2B8 ◄── P2: BL redirect → diag_tick()
 ├─ hid_feature_get/set switch tables ◄── P3: case 0x1C → diag report
 └─ assert_fail 0x08012B60 (kept) ◄── P4: BL redirect at entry → log_error() then original
patch module @0x0801F000 (≤ 4 KB, built with arm-none-eabi-gcc, -Os -mthumb -mcpu=cortex-m0)
 ├─ timing_table[]   configurable entries + validation against hardware limits
 ├─ diag_tick()      lock verification, counters, ring log, recovery state machine
 ├─ diag_report()    HID GET 0x1C: snapshot + log pages
 └─ log_error()      captures assert caller address + message pointer
```

### 2.1 Patch sites

| ID | Site | Change | Why it is low risk |
|---|---|---|---|
| **P1** | Panel descriptor v3/v4/v5 (`0x0801D770/794/7B8`, also `0x0801D7DC`): fields `num_timings`, `get_timing` | Replace two function pointers with module functions | Data-only change. The stock init code path, `tc_dsi_init`, computes the DSI registers from whatever entry it is given, as proven by emulation. |
| **P2** | One `BL` in the display-task loop, next to the mailbox service at `0x0800F2B8` | Redirect to `diag_tick()`, which calls the original target first, then does its own work | A single 4-byte instruction. It runs in the display task context, so its I2C use is serialised with stock traffic. |
| **P3** | Switch offset entries for report 0x1C in `hid_feature_get` (table `0x0800F57C`) and `hid_feature_set` (table `0x0800FAEA`) | Point to module handlers. 0x1C is unused: it currently goes to the default case. | Unused ID, so no stock behaviour changes. The handler must follow the case's register contract; verify in the emulator. |
| **P4** | `assert_fail 0x08012B60` entry | Trampoline: log caller and message to the ring, then run the original | Error path only |
| **P5** | Image header CRC-32 at `+0x08` | Recompute | Required by the loader |

Everything else is byte-identical to stock. The build tool verifies this (M1).

### 2.2 Configurable display timing
- **Mechanism:**
  - `num_timings()` returns N. `get_timing(i)` returns entries from `timing_table[]` in module flash.
  - The stock refresh classifier (`0x0800F12C`, buckets 60–110 Hz from `0x85C1`) passes the class to `panel_get_timing 0x08012A0C`. That selects the matching entry, and `tc_dsi_init` derives `0x0170`, `0x018C`, `0x0190` and FBD from it.
  - **Entry 0 is the exact stock entry**, byte-copied from the original `get_timing` constants, so class 90 is unchanged.
- **Entry format:** the same struct the stock `get_timing` fills. That is mandatory, because the stock consumer reads it. Fields: hActive, HFP, HSW, HBP, vActive, VFP, VSW, VBP, refresh, pixel clock, lane-rate code.
- **Validation at build time** (`patch_build.py`) and again at runtime (`timing_valid()`). An entry that fails is skipped, which falls back to entry 0:

  | Check | Rule |
  |---|---|
  | Pixel clock | ≤ 297.0 MHz (HDMI RX), and ≤ the firmware's 319 MHz assert |
  | Lane rate | 700–1000 Mbps. The datasheet allows 1 Gbps; the firmware guard is 700–1100. The stricter bound wins. |
  | Lane need | `(810 + hblank_bytes) × 8 / line_time` ≤ the chosen lane rate |
  | Active size | hActive = 2160, vActive = 1200 (panel fixed) |
  | Blanking | vblank ≥ 7 lines |
  | Horizontal total | hTotal = 2240 (other values failed on hardware) |
  | Lane-rate code | only codes the stock `tc_dsi_init` accepts (950 / 985), unless a later milestone extends that safely |
- **Optional runtime override:** a SET 0x1C sub-command writes one candidate entry to RAM (≈ 24 B). It applies at the next re-init, is never persisted, and passes the same `timing_valid()`. A power cycle returns to the flash table.

### 2.3 Diagnostic logging
- **Ring buffer:** 32 records × 8 B = 256 B in the free SRAM.

  | Field | Size |
  |---|---|
  | timestamp | 32-bit RTOS ms tick |
  | code | 8-bit |
  | arg | 8-bit |
  | value | 16-bit |

  Codes:

  | Code | Meaning | Value |
  |---|---|---|
  | `LOCK_OK` / `LOCK_LOST` | lock state change | `0x8520` contents |
  | `CLASS` | refresh class change | new class |
  | `REINIT` | re-initialisation started | attempt number |
  | `FALLBACK` | fell back to entry 0 | n/a |
  | `ASSERT` | assert fired | low 16 bits of the caller address |
  | `I2C_ERR` | I2C failure | n/a |
  | `PANEL_STATUS` | panel status read | DCS `0x0A` result |
  | `TIMING_REJECT` | entry failed validation | entry index |
- **Snapshot** (≤ 60 B, one HID report): see `tc358870_diagnostics_strategy.md` §6. ChipID, `0x8520`, `0x85C1`, HDMI interrupt bytes, PLL/line registers both links, active entry index, counters (lock losses, re-inits, fallbacks, asserts, I2C errors), uptime.
- **Transport:** GET 0x1C. Sub-pages: 0 = snapshot, 1…4 = log pages. SET 0x1C sub-commands: clear log, select page, timing override.
- **Read-only by default.** No sub-command writes bridge registers. Raw access stays on the stock report 0x17.

### 2.4 Clock-lock verification
`diag_tick()` runs at about 10 Hz in the display-task context:
1. Read `0x8520` and require `(v & 0x9E) == 0x9E`: S_SYNC, S_HDMI, PHY_SCDT, PHY_PLL and TMDS. These bit names come from the sister chip TC358743; confirm each bit in M3 by unplugging HDMI.
2. Read `0x85C1` and require it to lie in the bucket of the active entry. That shows the input frame rate matches the programmed DSI timing, which matters because the line rate must match within ±0.2 %.
3. Read back `0x02A0/0x04A0` (= 3: PLL on) and `0x02AC/0x04AC` (= the expected FBD) on both links. A mismatch means one link lost its configuration.
4. Every 1 s, read panel status DCS `0x0A` through the stock `mipi_read`. Require bits 4 and 2 set (sleep-out, display-on).
5. Both links must hold identical PLL and line registers. That checks dual-link consistency.

The lock is declared **OK** after 3 consecutive passes and **LOST** after 2 consecutive fails. The 200 ms debounce avoids reacting to a GPU mode switch.

### 2.5 Error recovery (state machine in the module; stock functions do the work)

| State | Entry condition | Action | Exit |
|---|---|---|---|
| RUN | lock OK | monitor | LOST, so go to WAIT |
| WAIT | lock lost | wait up to 2 s for the source. A GPU mode change or replug resyncs by itself through the stock class-change path. | OK, so go to RUN. Timeout goes to REINIT. |
| REINIT | still lost, or a link mismatch | Request the stock display-task re-init: set the same state flag the stock task uses for a class change, so `tc_dsi_init` and the panel init rerun. Log `REINIT n`. | OK goes to RUN. Up to 3 attempts. |
| FALLBACK | 3 failed attempts on a non-stock entry | Force entry 0 (stock 90 Hz timing) and re-init. Log `FALLBACK`. | OK goes to RUN, pinned to entry 0 until power cycle. |
| SAFE | fallback also fails | Stop re-init loops. Keep USB/HID alive for diagnostics and leave the panels off. Leave the system watchdog as the stock code configures it. | power cycle |

Rules:
- Recovery never writes outside the stock init sequence.
- It never touches flash, option bytes or SPI flash.
- It never retries faster than every 500 ms. That protects the OLED and avoids I2C saturation.

### 2.6 Recoverable original image

| Layer | Mechanism |
|---|---|
| Bootloader `0x08000000–0x0800BFFF` | **Never written.** The patch only targets the app region. It is the Oculus USB update path. |
| Original app | Stored read-only with SHA-256 (`backup/`). Restore through the Oculus runtime firmware update (stock bcd 0709) or by writing the app region over SWD. |
| Full chip | SWD dump (`stm32_full.bin`), if RDP is level 0. That is the only bootloader recovery. |
| Calibration | EEPROM 0x50 + SPI flash dumps (clip programmer) |
| Patched image identity | Different git hash / version so it is distinguishable. **Open risk:** the Oculus runtime may auto-reflash the stock firmware when it sees a mismatch. That works as a recovery path but also undoes the patch. Characterise this in M2. |

**Open gating question (M1):** whether the bootloader checks a signature in addition to the header CRC-32. If it does, patched images are rejected over USB, which is safe, and SWD becomes the only flashing route.

---

## 3. Configurable parameters vs hardware limits

| Configurable in firmware | Range allowed by this design | Hardware limit that bounds it | Source of limit |
|---|---|---|---|
| Timing entries (porches, vTotal, refresh) | vblank ≥ 7, vActive 1200, hActive 2160, hTotal 2240 | HDMI RX ≤ **297 MHz** pixel clock | Datasheet |
| DSI lane rate (FBD) | 700–1000 Mbps; stock codes 950 / 985 | ≤ **1 Gbps per lane**, 4 lanes per link | Datasheet |
| Derived DSI line period / HSW / HBP | computed by stock `tc_dsi_init` | line rate must equal the HDMI line rate within about ±0.2 % (small line buffer) | Measured |
| Refresh-class buckets | stock buckets 60–110 Hz | n/a (software) | Firmware |
| Lock thresholds, debounce, retry counts | as in §2.4–2.5 | n/a | Design |
| Log size and contents | ≤ 256 B RAM | **472 B free SRAM, 4,100 B free flash** | Measured |
| Panel DCS init | **not configurable.** Stock bytes kept. | Panel vendor registers undocumented; OLED stress risk | n/a |
| Splitter / dual-link routing | **not configurable.** Stock values kept. | 2 × 1080 halves, skew < 10 ByteClk, one HDMI clock for both eyes | Datasheet |
| Active rows / width | **fixed** 2160 × 1200 | the panel latches exactly 1200 rows and rejects other widths | Measured |
| Minimum vertical blank | ≥ 7 | the panel flickers at 6 | Measured |
| HDMI input clock | **not settable** by firmware; the GPU and EDID decide | 297 MHz receiver | Datasheet |

Consequence:
- Full 1200-row timings are valid up to about 110 Hz. 110 Hz sits at the 297 MHz edge.
- Higher rates need fewer rows, and that is a PC-side EDID choice.
- No firmware parameter can exceed the HDMI or DSI limits.

---

## 4. Development plan

Every milestone leaves the headset recoverable. Work on a **spare headset** from M2 on.

| # | Milestone | Deliverables | Acceptance criteria |
|---|---|---|---|
| **M0** | Backup and baseline | `backup/` set per `firmware_acquisition_workflow.md`; boot-time I2C1/I2C2 logic capture; HID 0x17 register snapshot; TE period and L/R skew at 90 Hz | Two SWD reads identical (or package-only path documented); APP MATCH; `check_image.py` all PASS; baseline capture archived with SHA-256 |
| **M1** | Build pipeline, identity build | `tools/patch_build.py`: stock bin + patch list + module ELF in, image + CRC out, with a diff report of changed bytes | With zero patches the output is **byte-identical** to stock (md5 `351718c9…`). With the module only (no hooks), only bytes ≥ `0x0801EFFC` and the CRC differ. Signature question answered: bootloader inspected (SWD dump) or a benign test image tried. |
| **M2** | Flash path and no-op patch | Image with P5 only plus a version-string change; flashing procedure (SWD app-region write, or the Oculus path if no signature); Oculus auto-update behaviour recorded | The headset boots and shows a picture at 90 Hz. The boot I2C2 capture is identical to M0 apart from timing jitter. The Oculus update restores stock (md5 back to stock) and the recovery drill passes. |
| **M3** | Diagnostics, read-only (P2, P3, P4) | `diag_tick`, ring log, GET 0x1C, host reader script | Snapshot values equal the same registers read over report 0x17. No `ASSERT` or `I2C_ERR` over 1 h at 90 Hz. Display-task loop period within 5 % of M2 (measured by TE jitter and log timestamps). The SRAM region above `0x20003E28` holds a guard pattern and was not touched by stock code (checked over SWD). |
| **M4** | Clock-lock verification | §2.4 logic and log codes | HDMI unplug gives `LOCK_LOST` within 300 ms. Replug gives `LOCK_OK` with `0x85C1` in bucket. GPU 90 ↔ 60 Hz switches log `CLASS` with no false LOST. Each `0x8520` bit confirmed by observation. Zero false LOST in 1 h. |
| **M5** | Error recovery | §2.5 state machine | 50 HDMI hot-plug cycles all return to RUN. Corrupting one link's line register via report 0x17 is detected as a link mismatch and REINIT restores the picture. A forced invalid entry gives TIMING_REJECT, then FALLBACK to entry 0 with the picture restored. No re-init faster than 500 ms. Log shows the full sequence. |
| **M6** | Configurable timing (P1) | `timing_table[]` with entry 0 = stock, plus validated entries (e.g. 100 Hz vTotal 1325 and 110 Hz vTotal 1207 at hTotal 2240 within 297 MHz); emulator diffs | Emulator: entry 0 writes are byte-identical to the stock trace. New entries give `0x0170/018C/0190` equal to the register-reference formulas (±1). Headset: each entry locks, `0x85C1` in bucket, TE period = 1/refresh ± 0.1 %, L/R TE skew < 1 line, all 1200 rows visible, 1 h without LOST. Out-of-limit entries are rejected at build time. |
| **M7** | Release and recovery drill | Release image + SHA-256, change log, restore procedure | On a fresh headset: flash, run M3–M6 checks, then restore stock (md5 match) by both the Oculus update and SWD. Documented time to recover < 15 min. |

Test assets reused at every milestone:
- `tools/emu.py` for each hook and entry before flashing.
- `tools/check_image.py` on every built image; the header CRC must match.
- Logic analyser on I2C2 with the M0 capture as reference.
- Scope on TE left/right.

## 5. Risks

| Risk | Mitigation |
|---|---|
| Bootloader requires a signature | M1 gate. If it does, use SWD-only flashing and never use USB update for patched images. |
| Oculus runtime overwrites the patch | Characterise in M2. Run without the Oculus service during tests. |
| The free SRAM is used by the stack at peaks | M3 guard-pattern check. If used, shrink the log to 16 records. |
| P3 handler breaks the switch's register contract | Emulate the GET/SET dispatch with report 0x1C before flashing. |
| A lane-rate code other than 950/985 asserts in `tc_dsi_init` | Keep those codes until a later milestone patches the check with emulator proof. |
| Wrong DSI timing on the OLED | All entries pass §2.2 validation. Recovery falls back to stock. Use a spare headset first. |
