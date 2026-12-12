# Ghidra guide and function map: CV1 HMD STM32F072 application

Image: `CV1_HMD_Main_Application.2018-06-27_392eb91495.bin` (md5 `351718c9…6316`). All addresses below are absolute, for a load base of `0x0800C000`.

Confidence levels:

| Level | Basis |
|---|---|
| **HIGH** | At least one of: behaviour confirmed by Unicorn emulation; a unique string reference; a hardware-register constant (RCC, I2C, SPI base) that only that function uses; a vector-table entry. |
| **MEDIUM** | Role inferred from the call graph, call order or the data it touches. No direct proof. |
| **LOW** | Name guessed from position or pattern. |

---

## 1. Import into Ghidra

1. File → Import File. Format **Raw Binary**. Language **ARM / Cortex / little / 32** (`ARM:LE:32:Cortex`).
2. Options → Base Address **`0x0800C000`**. Load the whole file; the 0x20-byte header is part of the flash image.
3. Window → Memory Map → add:
   - `SRAM` at `0x20000000`, length `0x4000`, RW, uninitialised.
   - `PERIPH` at `0x40000000`, length `0x08002000`, RW, volatile, uninitialised.
   - `SYSMEM` at `0x1FFFC800`, length `0x3800`, R. Optional: UID, flash size, option bytes.
4. **Do not auto-analyse yet.** First run `firmware-map/tools/ghidra_label_cv1.py` (Script Manager → add directory `firmware-map/tools` → run). It disassembles and names 53 functions, types the vector table, header and panel descriptors, and labels the SRAM globals.
5. Then Analysis → Auto Analyze, with the defaults plus "ARM Aggressive Instruction Finder" **off**. That finder turns tables into fake code.
6. Optional: load an STM32F072 SVD with the SVD-Loader script, to get peripheral register names on `0x4000xxxx` accesses.

All 53 script addresses were checked against the Capstone recursive-descent listing: every one is a function entry.

---

## 2. Requested items

| Item | Address | Name (script) | Conf | How to find it yourself |
|---|---|---|---|---|
| **Reset handler** | `0x0801A544` | `Reset_Handler` | HIGH | Vector table word 1 at `0x0800C024` = `0x0801A545`. Clear the Thumb bit. |
| **Main init** | `0x0800C0E4` | `main` | HIGH | The last call in Reset_Handler. It calls `i2c_init`, `spi_init`, then `os_task_add` six times. |
| **Clock config** | `0x080193F4` | `SystemInit_clock` | HIGH | The only function touching both RCC `0x40021000` and FLASH `0x40022000`: FLASH_ACR=0x11, HSE ×3 PLL = 48 MHz. Called first from Reset_Handler. |
| **I2C init** | `0x080179C4` | `i2c_init` | HIGH | Loads I2C1 `0x40005400` and I2C2 `0x40005800` and calls RCC enable `0x08019704`. Called only by main. |
| **I2C transfer core** | `0x08017678` / `0x080177CC` | `i2c_master_xfer` / `i2c_master_read` | HIGH | Both I2C bases appear in their literal pools. Their only callers are the wrappers below. |
| **I2C write / read API** | `0x08017A98` / `0x08017AA4` | `i2c_write` / `i2c_read` | HIGH | Thin wrappers. Every device driver calls them, wrapped by lock `0x08017A70` / unlock `0x08017A84`. |
| **Bridge register write / read** | `0x08012508` / `0x080124E0` | `tc_write` / `tc_read` | HIGH | 16-bit register address argument. Emulation shows the TC358870 register stream (ChipID 0x0000 read first). |
| **Bridge (DSI) init** | `0x0800E24C` | `tc_dsi_init` | HIGH | Emulated end to end. Writes SysCtl, `0x0108…0x027C` for both links (+0x200), `0x5000` splitter, `0x0004=7`. Polls `0x8520`. |
| **HDMI-RX init + power sequence** | block `0x0800ECC0–0x0800EF20` inside `task_display 0x0800EBD0` | `task_display` | HIGH | `gpio_write(0x0E03…)` = PE3 power steps at `0x0800ECC0`. The literal `0x854A` (INIT_END) is at `0x0800EF1A`. This is inline code, not a separate function. |
| **Video timing config** | `0x08012A0C`, `0x0800E24C` | `panel_get_timing` | HIGH | `panel_get_timing` returns the 2160×1200 / 296.76 MHz entry. `tc_dsi_init` turns it into `0x0170` / `0x018C` / `0x0190`. Proven by emulation diffs with modified timings. |
| **Refresh classification** | `0x0800F12C` (inside `task_display`) | n/a | HIGH | Reads `0x85C1` and compares against ranges 89–167. |
| **Error handling** | `0x08012B60` | `assert_fail` | HIGH | `assert(cond, msg)`. Used by 269 call sites. Its message argument points at strings such as "UH2D Raw set length invalid". |
| Fault handlers | `0x0801A5C2`, `0x08012BA0`, `0x0801A5A8` | `HardFault_Handler`, `NMI_Handler`, `Default_Handler` | HIGH / MED / HIGH | Vector table entries 3 and 2; the default handler is the repeated vector, a `b .` loop. |
| **Display activation** | `0x08011BDC` (panel v3 init), the `0x0800E24C` tail | `panel_v3_init` | HIGH | Called through `g_panel->init` (`0x20001884`, descriptor `0x0801D770`). Sends DCS `11` (sleep-out), 120 ms, … `29` (display on). The tail of `tc_dsi_init` sets ConfCtl0=7 first. |
| Panel ID / select | `0x08012808`, `0x0800EA4C` | `tc_dsi_read_panel_id`, `panel_select` | HIGH / MED | DCS 0xDB read; the selector picks among descriptors v2 to v5. |
| DSI command path | `0x08012568`, `0x080126F4` | `tc_dsi_cmdq_push`, `tc_dsi_write` | HIGH | Literal `0x0504` (DCSCMD_Q) and a `0x0502` busy poll |

Full list (tasks, SPI, HID, RTOS, panel vtables): see `FUNCS` / `DATA` in `tools/ghidra_label_cv1.py`. Each entry carries a confidence tag that the script copies into a plate comment.

---

## 3. Telling code from tables and configuration data

### 3.1 Region map of this image
| Range | Content | How identified |
|---|---|---|
| `0x0800C000–0x0800C01F` | Image header (CRC-32 at +8) | CRC check passes; not reachable as code |
| `0x0800C020–0x0800C0DF` | Vector table, 48 DWORDs | First word SP `0x200021C8` (SRAM); the rest are odd flash addresses or 0 |
| `0x0800C0E4–~0x0801C0xx` | Code, with **literal pools interleaved** after functions | 610 function entries by recursive descent from the vectors |
| `~0x0801C5BC–0x0801DAxx` | `.rodata`: assert strings, panel DCS tables (`0x0801D56D`, `0x0801D5ED`), panel descriptors (`0x0801D74C…0x0801D7DC`) | ASCII runs; function-pointer arrays |
| `0x0801EB44–EOF` | `.data` initialiser image (copied to `0x20000100`, 0x4B8 B) | The source address used by the Reset_Handler copy loop |

### 3.2 Rules that work on this binary
1. **Follow control flow, never linear sweep.** Start from the vector-table targets, then follow `BL` / `B` / `BX`. Bytes never reached are data until proven otherwise. Linear disassembly of a literal pool produces plausible garbage such as `lsls r1, r5, #8` runs.
2. **Literal pools.** Every `ldr rX, [pc, #imm]` points to a word-aligned constant just after the function's final `pop {…, pc}` / `bx lr`. Those words are data. Type them as DWORD. They are the best clues to function role:

   | Constant range | Meaning |
   |---|---|
   | `0x4000xxxx` | peripheral base |
   | `0x2000xxxx` | global variable |
   | `0x0801Cxxx–0x0801Dxxx` | string or table |
   | small values like `0x854A` | bridge register numbers |
3. **Switch tables (key trap here).** `bl 0x0801A604` (`__gnu_thumb1_case_uhi`) is *followed in-line* by a table of u16 offsets. Ghidra decodes this table as instructions unless told otherwise.
   - Example: the 35-entry table at `0x0800F57C` in `hid_feature_get` and at `0x0800FAEA` in `hid_feature_set`.
   - Fix: clear the code (C key), apply `word[n]`, and add the computed targets (`table + 2·entry`) as code references. Set the function's "switch" override, or call `disassemble()` on each target.
4. **Function-pointer tables.** Arrays of odd values inside the flash range (`0x0801D770 = {3, 0x08011BDD, 0x08011D0D, …}`) are vtables: apply a struct, then disassemble the targets minus 1. In this image the main callers of the panel functions are indirect, so many panel functions show **0 callers** until the vtable is typed.
5. **Strings.** Runs of printable bytes ending in NUL. The `assert_fail` message arguments give the subsystem name of their caller ("UH2D", "SPI Flash", "EEPROM", "NRF").
6. **Configuration tables.** Recognise them by values that match hardware facts:

   | Value seen | Meaning |
   |---|---|
   | `2160`, `1200` | panel resolution |
   | `8/32/40`, `50/2/220` | porch / sync widths |
   | `296760` (kHz) | pixel clock |
   | DCS opcodes `F0 5A 5A`, `B2 …`, `11`, `29` | panel init commands |
   | the EDID header `00 FF … 00` | EDID |

   If a range has no code references *into* it and only `ldr` references *to* its start, it is a table.
7. **Entropy / opcode-density check.** Thumb code is dense in `0x4xxx` / `0xBxxx` / `0xFxxx` halfwords (push/pop/BL). Tables show repeating strides, such as 4-byte pointers or 2-byte offsets. `tools/check_image.py` gives whole-image numbers. In Ghidra, Window → Entropy and Window → Overview Colour show code (blue) vs data at a glance.
8. **Alignment.** Every function starts on an even address. Literal pools and pointer tables are 4-byte aligned. A "function" starting at an odd file offset or in the middle of a string is a false positive.
9. **Cross-check with emulation.** Running a candidate function in `tools/emu.py` either produces sane register and I2C traffic or faults immediately. Data mis-decoded as code faults on the first undefined instruction.

### 3.3 Known false-positive spots after auto-analysis
- `0x0800F57C…0x0800F5C0` and `0x0800FAEA…`: switch offset tables shown as `lsls`/`movs`.
- `0x0801D56D…`: DCS tables, which start on an odd address because they are byte-packed. Never code.
- The space after `0x0801C02C`, the last function: library constants and rodata. Check before accepting any function Ghidra creates there.
