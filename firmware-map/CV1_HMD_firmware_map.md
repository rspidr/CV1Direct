# CV1 HMD main firmware (STM32F072VB + TC358870XBG) — architecture map

**Image:** `CV1_HMD_Main_Application.2018-06-27_392eb91495.bin` (77,820 bytes)
Taken from `C:\Program Files\Oculus\Support\oculus-runtime\server-plugins\Firmware\firmware.zip` → `firmware/cv1/hmd_stm/`.
Metadata: md5 `351718c9e0f4f2c59147f8f6e2451316`, git `392eb914…`, built 2018-06-27 20:55:28, bcd-version `0709`.

**How this was made:** static disassembly with Capstone (recursive descent from the vector table, `tools/thumbdis.py`), plus Unicorn emulation of the TC358870 init routine with I2C/GPIO/delay calls stubbed (`tools/emu.py`). Nothing ran on hardware.

Confidence labels:
- **[O]** Observed directly in code or data.
- **[E]** Emulated: register order and values come from emulation with stubbed reads. Branches that depend on real hardware status may differ.
- **[I]** Inferred: register names, signal roles and rail names. Treat these as hypotheses.

---

## 1. Image layout and memory map

| Item | Address / value | Notes |
|---|---|---|
| Image header (32 B) | file 0x00 → `0x0800C000` | `"Oculus"`, ver `0x0100`, CRC32? `0xBE75529A`, length `0x00012FDC` (= payload), target `"CV1"` [O] |
| Vector table | `0x0800C020` (file 0x20) | 48 entries; initial MSP `0x200021C8` [O] |
| Load base | `0x0800C000` | Confirmed: Reset/HardFault/default handlers decode correctly only at this base [O] |
| Bootloader | `0x08000000–0x08007FFF` | Inferred from flash pointer range [I] |
| USB-hub image | `0x08008000…` | Task T1 references `0x08008000`, string `"USB HUB image not found"` [O/I] |
| `.data` LMA → VMA | `0x0801EB44` → `0x20000100`, 0x4B8 B | Reset copy loop [O] |
| `.bss` | `0x200005B8–0x20003E28` | zeroed [O] |
| Main stack | `0x20001DC8–0x200021C8` (1 KB) | painted `0xCDCDCDCD` [O] |
| SRAM vector copy | `0x20000000` (0xC4 B) | Cortex-M0 has no VTOR → `SYSCFG_CFGR1.MEM_MODE=3` [O] |
| Boot mailbox | `0x200000FC` | `0xNNACCE55`, NN = boot reason/request (00/01/02/03/04) [O] |
| `SystemCoreClock` | `0x20003E24` = 48,000,000 | [O] |
| Display state struct | `0x20001238` | flags, persistence args (+0x0D/+0x0E), refresh class (+0x20), sync flag (+0x78) [O] |
| `g_panel` (panel vtable ptr) | `0x20001884` | [O] |
| I2C mutex table | `0x20001C90` | one per bus [O] |
| EEPROM/config cache | `0x200005C8` | +2 = cached panel version [O] |

## 2. Startup path

| Function | Role |
|---|---|
| `0x0801A544` Reset_Handler | PSP=0. Copy `.data`, zero `.bss`, paint main stack. Then `SystemInit()` then `main()` [O] |
| `0x080193F4` SystemInit | Clock tree (§3) [O] |
| `0x0800C0E4` main | Board and peripheral bring-up, 6 tasks, scheduler start. Never returns [O] |
| `0x08017C40` board_init | Self-relocation check (writes `0x01ACCE55` and resets on mismatch). Copies vectors to SRAM, remaps SRAM to 0x0 [O] |
| `0x08017C2C` system_reset | `SCB->AIRCR = 0x05FA0004` [O] |
| `0x08017C90/CB0/CE0/D08` | Boot-mailbox decode/clear (`0x00ACCE55`, `…FD5331AB`, `…FC5331AB` compares) [O] |
| `0x08012FB0` | SCB/NVIC priority setup [O] |
| `0x08013040` os_task_add(fn, stack, size, prio) | Custom cooperative/preemptive kernel (`os_init`/`os_start`/mutex strings) [O] |
| `0x0801350C` os_start | `0x00ACCE55` key [O] |
| SVC `0x0801A4C8`, PendSV `0x0801A4DC`, SysTick `0x0801A4F0` | Each calls a C handler (`0x08013B3C`/`0x080137A0`/`0x080134E0`). The shared context-switch tail is at `0x0801A504` [O] |
| `0x0801331C` os_sleep_ms(ms) | Used for all power-sequence delays [O] |
| `0x08012B60` assert(msg, cond) | 269 callers. Prints `ASSERT "…"` to the debug UART [O] |

**Tasks created in main** (stack 0x470 B each) [O]:

| Task fn | Stack | Prio | Role |
|---|---|---|---|
| `0x0800D788` | `0x20002AA8` | 0 | Timing/sync (PD13/PD14, floats). Role uncertain [I] |
| `0x08010A80` | `0x200037F8` | 1 | System: USB hub config (I2C1 @0x60), nRF "DRW" protocol, version strings |
| `0x0800DFA4` | `0x20003388` | 2 | IR-LED driver ("Grayscale/Dot Correction" → TLC59xx-class), PWM on PF9/PA2 [I] |
| **`0x0800EBD0`** | `0x20002F18` | 2 | **Display task**: power sequencing, TC358870, EDID, panel |
| `0x0800D184` | `0x200021C8` | 3 | EEPROM (I2C1 @0x50, PE5/PE6): serial, calibration, panel version |
| `0x0800C638` | `0x20002638` | 3 | Sensor (I2C1 @0x39, PE14/PE15). Likely proximity sensor [I] |

Before `os_start`, main waits for **PC9** to go high (timeout counter 0x19A280). It then starts TIM14 PWM on **PA7** and sets PC7=1 [O]. Role of PC9/PA7 unknown [I].

## 3. Clock tree (`SystemInit` @ `0x080193F4`) [O]

1. `RCC_CR |= HSION`. Reset CFGR/CR/CFGR2/CFGR3/CR2/CIR to defaults.
2. `HSEON`. Poll HSERDY up to 0x5000 tries. On failure: `bkpt`.
3. `FLASH_ACR = 0x11` (prefetch on, 1 wait state).
4. `CFGR`: HPRE/PPRE = /1, `PLLSRC = HSE/PREDIV` (PREDIV=/1), `PLLMUL = ×3`.
5. `PLLON`. Wait PLLRDY. `SW = PLL`. Wait SWS = PLL.

**SYSCLK = HCLK = PCLK = 48 MHz.** That implies a **16 MHz HSE crystal** [I: 48/3]. I2C1/I2C2 kernel clock = SYSCLK (`0x08019704(0x10)`).

## 4. Peripheral API layer (HAL)

Pin IDs are 16-bit: `((0xA + port) << 8) | pin`, so `0x0A09` = PA9 and `0x0E03` = PE3. PA13/PA14 (SWD) are rejected [O].

| Function | Signature (inferred from use) |
|---|---|
| `0x0801602C` | `gpio_output(pin, flags, initial)`. Flags: bit0 = OD+pull-up, bit1 = pull-down, bit2 = open-drain, bit4 = low speed, bit5 = medium speed, default = PP high speed [O] |
| `0x08015FAC` | `gpio_write(pin, level)` (57 callers) |
| `0x080163E8` | `gpio_read(pin)` |
| `0x08015084` | `gpio_input(pin, pull)` (0 = none, 2 = pull-down) |
| `0x08015F1C` / `0x08015F30` | `gpio_irq_attach(pin, prio, callback[, ...])` (EXTI) |
| `0x080158BC` / `0x08015A70` / `0x08015C28` | UART TX / RX / RTS pin assign |
| `0x08016F10` | `uart_init(n, flags, baud)` |
| `0x080160F4` / `0x0801622C` / `0x080179C4` | I2C SCL / SDA assign, `i2c_init(bus, speed_flags)` |
| `0x08017630` | I2C TIMINGR select: flag 0x10 → `0x50330309` (400 kHz @ 48 MHz). Default → `0xB0420F13` (100 kHz). Flag 4 → `0xB042C3C7` |
| `0x08017A70` / `0x08017A84` | `i2c_lock(bus)` / `i2c_unlock(bus)` (kernel mutex) |
| `0x08017A98` | `i2c_write(bus, addr8, buf, len)` → `0x08017678` |
| `0x08017AA4` | `i2c_write_read(bus, addr8, wbuf, wlen, rbuf, rlen)` → `0x08017678` + `0x080177CC` |
| `0x0801544C` / `0x080155C8` / `0x08015740` / `0x0801737C` / `0x0801753C` | SPI SCK / MOSI / MISO, `spi_init` (DMA), `spi_set_speed` |
| `0x0801513C` / `0x08016AE8` / `0x08016D40` | PWM pin, timer PWM setup, one-pulse trigger |
| `0x08014790` | ADC init |
| `0x08014968` | microsecond timestamp |
| `0x08013D1C` / `0x08013FA8` / `0x0801406C` | Bit-banged SWD init / IDCODE check (`0x0BB11477` or `0x0BC11477`) / memory write |

I2C addresses are passed in 8-bit form (7-bit `<< 1`). 10-bit addressing is rejected.

## 5. GPIO assignment (from `main` and the display task) [O, roles I]

| Pin | Config | Role |
|---|---|---|
| PA9 / PA10 | USART1 TX/RX, 115200 | Debug console (`0x08012AD8(1)` selects it for printf) |
| PB6 / PB7 | I2C1 SCL/SDA, 400 kHz | EEPROM 0x50, sensor 0x39, USB hub 0x60 |
| **PB10 / PB11** | **I2C2 SCL/SDA, 400 kHz** | **TC358870 (7-bit 0x0F, 8-bit 0x1E)** |
| PB3 / PB5 / PB4 | SPI1 SCK/MOSI/MISO, 4 MHz, DMA | IR-LED driver (T2) [I] |
| PD8 / PD9 / PD10 | USART3, 1 Mbaud | nRF51 radio link ("HMD_RF") |
| PD0 / PD1 | Bit-bang SWD | nRF51 programming/handshake. Writes 1 to nRF `0x40000544` (POWER.RESET) |
| **PC13** | out PP, init 0 | Display power master. Written first on power-up/down [I] |
| **PE3** | out PP, init 0 | Display rail 1 (first on, last off) [I] |
| **PE4** | out PP, init 0 | Display rail 2 [I] |
| **PF3** | out PP, init 0 | Display rail 3 [I] |
| **PA1** | out PP, init 0 | Display rail 4 (last on, first off) [I] |
| **PC0** | out PP, init 0 | Panel reset (RESX). Raised after DSI-TX PLL lock, before lane enable. Lowered on sync loss and power-down [I] |
| PA6 | input, EXTI → `0x0800E1D4` | Display-on request level (stores level, wakes display task). Possibly HDMI +5V detect [I] |
| PF10 | input pull-down, EXTI → `0x0800E1C4` | Wakes display task (likely TC358870 INT) [I] |
| PE7 | pulse-trigger input, EXTI → `0x0800E22C` | Frame-sync input: timestamps frames, fires TIM16 one-pulse [I] |
| PE9 / PE8 | TIM1 outputs | Vsync-locked pulse/persistence timing (`0x0800EA4C`) [I] |
| PC11, PB12, PB9, PC10, PA3, PB0, PA2, PE11, PE12, PD13, PD14, PC6, PC7, PC8, PD15 | GPIO outputs | Misc. enables, roles not traced |
| PC12, PE14, PE15 | open-drain, init 1 | PE14/PE15 driven by the sensor task |
| PC3, PC9 | input pull-down, EXTI | PC9 gates scheduler start |

## 6. Display power sequencing (display task `0x0800EBD0`) [O]

**Power-up**
1. `PC13` ← on
2. `PE3`=1, wait 5 ms
3. `PE4`=1, wait 5 ms
4. `PF3`=1, wait 5 ms
5. `PA1`=1, wait 5 ms
6. Lock I2C2. Read TC358870 ChipID (reg `0x0000`). It must equal **`0x4700`**, else assert `"LCD controller cannot be found"`.
7. Build the EDID (§8). Initialise the HDMI receiver and upload the EDID (§7a). Assert HPD. Set `INIT_END`.

**Power-down** (reverse order)
1. Pulse timer off (`0x0800C608(0)`, `0x0800EA4C(0)`)
2. `PC0`=0
3. `PA1`=0, wait 5 ms
4. `PF3`=0, wait 5 ms
5. `PE4`=0, wait 5 ms
6. `PE3`=0

**Run loop** (event wait, 250 ms timeout via `0x08013288`):
1. Clear HDMI interrupts (`0x8500–0x850B` ← 0xFF, `0x0014`).
2. Read **`0x85C1` (16-bit frame period)** and classify the refresh rate (§9).
3. Read `SYS_STATUS 0x8520`. Bits `0x90` (sync + HDMI) set means the input is good.
   - Input becomes good: run `0x0800E24C` (DSI-TX + panel bring-up).
   - Input is lost: run `0x0800E208`. That sets ConfCtl0=4, `PC0`=0, SysCtl=`0x7E00`: bridge cores held in reset, panel in reset.
   - Refresh class changes: tear down, then rerun `0x0800E24C`.
4. Service host requests: brightness, pentile mode, shutter/persistence, raw register get/set (`0x08012A60`/`0x08012AA0`), DSI read/write.

## 7. TC358870 driver

| Function | Role |
|---|---|
| `0x08012508` | `tc_write(reg16, len{1,2,4}, value)`: I2C2 @0x1E, big-endian address, little-endian data [O] |
| `0x080124E0` | `tc_read(reg16, len, buf)` [O] |
| `0x080124FA` | Read ChipID (`0x0000`) [O] |
| `0x08012568` | DSI command enqueue: `0x0504 DCSCMD_Q`. Long packets use a `0x8000\|DT` header, then length, then 16-bit words. Ends with a `0x0502` busy poll (bit 1, 100 tries) [O] |
| `0x080126F4` | `dsi_write(mode, buf, len)`. Mode 1 = Generic (DT `0x03/0x13/0x23` short, `0x29` long). Mode 2 = DCS (`0x05`, `0x15`, `0x39`) [O] |
| `0x080125D0` / `0x08012738` | DSI read (set max return size DT `0x37`, read via `0x01A0`/`0x01BC`) [O/E] |
| `0x0800E24C` | Full DSI-TX + panel bring-up (§7b) [E] |
| `0x0800E208` | Bridge core reset + panel reset [O] |

### 7a. HDMI-RX init (display task, `0x0800ED4C–0x0800EF34`) [O]

Register names follow the Toshiba HDMI-RX family convention (TC358743/840/870) [I].

| Reg | Value | Likely meaning [I] |
|---|---|---|
| 0x0004 ConfCtl0 | 0x0004 | |
| 0x0002 SysCtl | 0x7F00, 50 ms, then 0x7E00, 50 ms | Block resets |
| 0x8410 / 0x8413 | 0x02 / 0x3F | HDMI PHY ctl / enable |
| 0x84F0 / 0x84F4 | 0x31 / 0x01 | APLL / DDC IO |
| 0x8540 (2 B) | 0x0FA0 | SYS_FREQ = 40.00 MHz refclk |
| 0x8630 / 0x8631 (2 B) | 0x80 / 0x061A | Lock-detect ref = 0x061A80 = 400000 (40 MHz / 100) |
| 0x8670 | 0x02 | NCO/audio ref mode |
| 0x8A0C (2 B) | 0x0FA0 | Second refclk setting |
| 0x8512–0x851B | 0xFF | Mask all HDMI interrupts |
| 0x85E0 / 0x85E4 / 0x85E3 | 1 / 1 / 0 | EDID mode = internal RAM, length = 0x0100 (256 B) |
| 0x8C00–0x8CFF | EDID bytes | Built at runtime (§8) |
| 0x85EC | 1 | |
| 0x002C / 0x002E | 0 / 0 | |
| 0x8600 / 0x8607 / 0x8652 | 0x11 / 0xFF / 0x70 | |
| 0x8671 / 0x8675 (4 B) / 0x8680 | 0 / 0 / 0 | |
| 0x8A00 / 0x8A01 / 0x8A02 / 0x8A08 | 0x02 / 0x12 / 0x42 / 0x30 | Video output format / CSC |
| 0x8544 | 0x10 | HPD output enable |
| 0x854A | 0x01 | INIT_END |
| ConfCtl0 / ConfCtl1 | 0x0004 / 0x0000 | |

### 7b. DSI-TX bring-up `0x0800E24C` [E — full trace in `tc358870_dsi_init_trace.txt`]

Before any writes it computes `f_DSI = (FBD+1) × 40 × 0.125 × 0.5` MHz. It asserts `350 < f_DSI < 550`. It also asserts the panel pixel clock (`htotal × vtotal × Hz`) is **≤ 319 MHz**.

Panel timing field +0x16 picks the PLL feedback divider:

| Field +0x16 | FBD | f_DSI | Lane rate |
|---|---|---|---|
| `0x3D9` (985) | `0xC4` | 492.5 MHz | **985 Mbps/lane** (all shipped panels) |
| `0x3B6` (950) | `0xBD` | 475 MHz | 950 Mbps/lane |

Sequence:
1. Read ChipID. ConfCtl0=4. SysCtl=`0x7E00`, 50 ms. SysCtl=`0x4800`, 50 ms. ConfCtl1=8.
2. IntStatus `0x0014`=`0x0FBF` (clear). IntMask `0x0016`=`0x0DFF`. HDMI int masks: `0x8512`=0xFD, `0x8513`=0xFE, `0x851B`=0xFD.
3. **DSI0** (regs `0x01xx/0x02xx`), then **DSI1** (+0x200, regs `0x03xx/0x04xx`), identical values:
   1. `0x0108`=1 (TX clock enable).
   2. `0x02AC`=`0x7000|FBD` = `0x70C4` (MIPI PLL config).
   3. `0x02A0`=1, 10 ms, then `0x02A0`=3 (PLL enable, then clock out).
   4. `0x010C`=1, `0x0110`=0x16, `0x0118`=0x14, `0x0120`=0x1388, `0x0124`=0, `0x0128`=0x007F0101, `0x012C`=0.
   5. `0x0130–0x014C` lane config `0x10000`/`0x5000`/`0x1000`.
   6. `0x0150`=0x160, `0x0154`=1, `0x0158`=0xC8, `0x0168`=0x2A, `0x0170`=0x39F, `0x017C`=1, `0x018C`=0xE, `0x0190`=0x11, `0x01A4`=0, `0x01C0`=0x15, `0x0214/0x021C/0x0224`=0.
   7. **D-PHY timing block** `0x0254–0x027C`: `05, 00230205, 000C0007, 00120006, 00005D00, 0E, 000C0008, 20, 1F, 00040003, 02`.
4. Wait 10 ms. **PC0 = 1** (panel out of reset). Wait 10 ms.
5. `0x011C`=1 and `0x031C`=1 (start both DSI TX). Wait 10 ms.
6. `0x0500 CMD_SEL`=0x000C (commands to both ports). `0x0110`=`0x0310`=6. ConfCtl1=8.
7. **Splitter:**
   - `0x5000`=0, `0x5008`=`hactive×24/16`=**0x0CA8** (3240), `0x500C`=0x8000.
   - `0x5080`=0, `0x5088`=0x0CA8, `0x508C`=0.
   - Splits 2160 into two 1080-pixel halves [I].
8. ConfCtl0=7, ConfCtl1=0 (video path on). Wait 20 ms.
9. Check `SYS_STATUS 0x8520`. Panel ID probe `0x08012808`: DCS `0x11`, read DCS `0xDB` (ID3), DCS `0x10`. Cache the ID in EEPROM (`0x0800CB38`).
10. `g_panel->init(persist_en, persist_val)`.

**DSI video timing (H/V porches) is not written to the bridge.** The DSI side follows the HDMI input timing through the splitter. The panel timing table only feeds the PLL choice, the line length, the 319 MHz check and the EDID.

## 8. Runtime EDID (`0x0801223C` base block, `0x080123E8` CEA-861 extension) [O]

| Field | Value |
|---|---|
| Vendor ID | **`0xD23E` ("OVR")** |
| Product ID | **`0x0004`** |
| Serial (32-bit) | 0 |
| Manufacture date | week 10, year 2015 |
| EDID version | 1.3 |
| Input | digital (0x80) |
| Gamma / features | 0x78 / 0xE2 |
| DTD #1 | Built from panel timing 0: pixel clock = `htotal × vtotal × Hz / 10000`, flags `0x1A` |
| Descriptor 0xFC (name) | `"Rift"` |
| Descriptor 0xFF (serial) | 16-byte serial from EEPROM (`0x0800CA70`) |
| Descriptor 0xFD (range limits) | **V 56–120 Hz, H 30–150 kHz, max pixel clock 320 MHz** |
| CEA extension | Tag 02, rev 3. HDMI VSDB: OUI 0x000C03, phys addr 1.0.0.0, **max TMDS 0x3C → 300 MHz**. Extra DTDs only when the panel reports more than 1 timing (shipped panels report 1) |

## 9. Video timing and refresh handling

**Panel timing struct** (filled by `g_panel->get_timing(idx, out)`, u16 fields) [O]:

| Offset | Field |
|---|---|
| +0x00 | hactive |
| +0x02 | HFP |
| +0x04 | HSW |
| +0x06 | HBP |
| +0x08 | htotal (computed) |
| +0x0A | vactive |
| +0x0C | VFP |
| +0x0E | VSW |
| +0x10 | VBP |
| +0x12 | vtotal (computed) |
| +0x14 | refresh Hz |
| +0x16 | DSI lane rate (Mbps) |

**Shipped timing** (identical in panel drivers v2, v3/4/5 and 0x51):

| Parameter | Value |
|---|---|
| Active | 2160 × 1200 @ **90 Hz** |
| Horizontal | HFP 8, HSW 32, HBP 40 → htotal 2240 |
| Vertical | VFP 50, VSW 2, VBP 220 → vtotal 1472 |
| Pixel clock | **296.76 MHz** |
| DSI lane rate | 985 Mbps |

Index ≠ 0 asserts `"Panel index is invalid"`. `0x08012A0C(refresh)` searches for a timing with a matching Hz and otherwise falls back to index 0.

**Input refresh classifier** (display task `0x0800F12C`): the `0x85C1` value is about 10000/Hz (a frame period in 100 µs units) [O/I].

| `0x85C1` value | Class |
|---|---|
| 89–91 | 110 Hz |
| 94–96 | 105 Hz |
| 99–101 | 100 Hz |
| 103–105 | 96 Hz |
| 110–112 | 90 Hz |
| 121–123 | 82 Hz |
| 132–134 | 75 Hz |
| 165–167 | 60 Hz |
| anything else | class unchanged |

When the class changes, the task tears down and reruns `0x0800E24C`.

What this means for above-90 Hz work [I]:
- The firmware recognises inputs up to 110 Hz.
- With one panel timing, the bridge setup is identical for every class. The PLL stays at 985 Mbps and the line length at 3240.
- Higher rates only work if the PC's timing fits the fixed 985 Mbps lanes and the 300 MHz TMDS limit in the EDID. In practice that means reduced blanking.
- The 319 MHz check uses the panel's 90 Hz table, not the input.

## 10. Panel driver (Samsung-style AMOLED command set) [O]

**Selection:** `0x08012858(version)`. The version is the panel's DCS `0xDB` (ID3) value, cached in EEPROM.

| Version | Descriptor | Function set |
|---|---|---|
| 2 | `0x0801D74C` | init `0x0801189C` |
| 3 / 4 / 5 (and default ≤ 0x4F) | `0x0801D770` / `0x0801D794` / `0x0801D7B8` | shared: init `0x08011BDC` |
| 0x51 (and > 0x4F) | `0x0801D7DC` | init `0x08011EF8` |

**Vtable layout** (9 words): `{version, init, deinit, shutter, brightness, direct_pentile, num_timings, get_size, get_timing}`. The panel API wrappers are at `0x080128B4–0x080129BC`.

**Production init `0x08011BDC(persist_en, persist_val)`.** DCS long/short writes; tables at `0x0801D56D` and `0x0801D5ED`:
1. Wait 20 ms. Unlock: `F0 5A 5A`, `F1 5A 5A`.
2. `B2 00 0E 04 B0`. Or `B2 hi lo 00 00` when persistence is enabled.
3. `B9 36 15`, `C1 00 2B`, `F4 02 10`, `36 02`, `B8 00 5A 74 03`, `C6 0A 1D`.
4. `F2 00 00 00 00 00 04 38 04 B0` (1080 × 1200 per eye).
5. `CA …` (34 B; one table with persistence, one without).
6. `F7 01`.
7. `11` (sleep out). Wait 120 ms.
8. Unlock: `F0`/`F1`/`FC 5A 5A`.
9. Read `B6`. Write it back with byte 18 = `0x49`.
10. `CB …` (51 B, two variants).
11. `F7 01`.
12. `35 01` (tearing effect on).
13. Lock: `F0`/`F1`/`FC A5 A5`.
14. Wait 20 ms.
15. `29` (display on).

**Other panel calls**
- **Deinit** `0x08011D0C`: `28`, wait 34 ms, `10`, wait 120 ms.
- **Brightness** `0x08011E08`: `C0 10 00 22 32 C0 D8 D8 {43|03}`, then `F7 01`, then lock.
- **Shutter** `0x08011D40`: rewrites `B2`, `CA`, `B6`, `CB`.

## 11. Other external devices (for completeness)

| Device | Bus / address | Code |
|---|---|---|
| EEPROM | I2C1 0x50 | T4 `0x0800D184`, helpers `0x0800C898`/`0x0800C8CE` |
| Sensor (proximity?) | I2C1 0x39 | T5 `0x0800C638`, helpers `0x0800C578`/`0x0800C5AA` |
| USB hub | I2C1 0x60 | T1 `0x08010A80` |
| nRF51 radio | USART3 1 Mbaud + SWD PD0/PD1 | main, `0x08013D1C`, `0x08013FA8` |
| IR-LED driver | SPI1 + PWM | T2 `0x0800DFA4` |

## 12. Not covered

- The task loops of T0, T1, T2 and T5 are only labelled, not traced.
- The USB feature-report protocol (`USB` IRQ `0x08017D44`) is not mapped.
- The HDMI-RX block was read statically. Emulating it crashed Unicorn, so branches that depend on live status reads are not exercised.
- Register names marked [I] are not verified against a TC358870 datasheet.
