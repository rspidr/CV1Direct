# CV1 display-controller firmware: development environment setup

Starting state checked on this PC (2026-12-10):
- **Installed:** Python 3.12, Git, winget.
- **Missing:** ARM toolchain, OpenOCD, STM32CubeProgrammer, Ghidra, sigrok.
- **Headset:** the HMD is **not plugged in** (only three Rift Sensors, VID 2833 PID 0211, were present).

Do the sections in order. Section 7 (backup) must be finished **before** anything is ever written to the headset.

---

## 0. What you can and cannot get

| Item | Where | Status |
|---|---|---|
| STM32 main application (0x0800C000+, 77,820 B) | `C:\Program Files\Oculus\Support\oculus-runtime\server-plugins\Firmware\firmware.zip` → `firmware/firmware/cv1/hmd_stm/CV1_HMD_Main_Application.2018-06-27_392eb91495.bin` | **Have it.** md5 `351718c9e0f4f2c59147f8f6e2451316`, bcd-version 0709 |
| nRF radio firmware (Touch link) | same zip, `cv1/hmd_rf/hmd_rf.2017-05-01_b1ae4f61ae.bin` | Have it |
| Earlier board revisions (EVT1/2/3 apps) | same zip, `es06`, `es09`, `es11` | Have them. Useful for diffing. |
| **STM32 bootloader** (0x08000000–0x0800BFFF, 48 KB) | only on the chip | **Not distributed anywhere.** Needs an SWD read; see §2.2 |
| **Per-unit calibration** (I2C EEPROM 0x50: "position calibration", plus SPI flash) | only on the headset | **Irreplaceable.** Back it up (§7) |
| TC358870 register map | Toshiba under NDA | Not available. Use `tc358870_config_interface.md` |

---

## 1. Required software (install now)

Run these in PowerShell. Each line installs one tool.

```powershell
winget install -e --id Arm.GnuArmEmbeddedToolchain
```
```powershell
winget install -e --id xpack-dev-tools.openocd-xpack
```
```powershell
winget install -e --id EclipseAdoptium.Temurin.21.JDK
```
```powershell
winget install -e --id Sigrok.PulseView
```
```powershell
winget install -e --id Microsoft.VisualStudioCode
```
```powershell
winget install -e --id akeo.ie.Zadig
```

Not on winget. Download these manually:
- **STM32CubeProgrammer** from st.com (free account required). It brings the ST-LINK USB driver and `STM32_Programmer_CLI`.
- **Ghidra 11.x** from the NationalSecurityAgency/ghidra GitHub releases. Unzip it to `C:\Tools\ghidra` and run `ghidraRun.bat`; it uses the Temurin 21 JDK above.

Python packages, in a project venv:
```powershell
py -3.12 -m venv C:\Users\keato\Desktop\cv1direct-driver\.venv
```
```powershell
C:\Users\keato\Desktop\cv1direct-driver\.venv\Scripts\pip install capstone unicorn hidapi pyusb intelhex
```

VS Code extensions: `marus25.cortex-debug` (SWD debugging through OpenOCD) and `ms-vscode.cpptools`.

Check everything after a terminal restart:
```powershell
arm-none-eabi-gcc --version; openocd --version; java -version
```

---

## 2. Firmware extraction methods

### 2.1 Application image from the Oculus package (no hardware, no risk)
```powershell
New-Item -ItemType Directory -Force C:\Users\keato\Desktop\cv1direct-driver\fw-orig
```
```powershell
Expand-Archive "C:\Program Files\Oculus\Support\oculus-runtime\server-plugins\Firmware\firmware.zip" C:\Users\keato\Desktop\cv1direct-driver\fw-orig
```
```powershell
Get-FileHash -Algorithm MD5 C:\Users\keato\Desktop\cv1direct-driver\fw-orig\firmware\firmware\cv1\hmd_stm\*.bin
```
The hash must be `351718C9E0F4F2C59147F8F6E2451316`. Image layout:
- A 0x20-byte header loads together with the code at **0x0800C000**.
- The header CRC-32 at offset 0x08 is zlib CRC over bytes 0x20…EOF.
- The vector table is at 0x0800C020.

### 2.2 Full flash read over SWD (needs opening the headset)
1. Find the SWD pads (SWDIO = PA13, SWCLK = PA14, NRST, GND, VDD). Look for a test-point cluster near the STM32 (LQFP100) on the main board. Confirm each pad with a continuity meter to the chip pins (PA13 = pin 72, PA14 = pin 76 on LQFP100). Pad locations are **not yet confirmed** for this board.
2. Connect an ST-LINK V2/V3. Power the headset normally over its own cable. Connect the ST-LINK VDD pin to the target 3.3 V **as a sense line only**; do not power the board from the ST-LINK.
3. Read the protection level first, without changing anything:
   ```powershell
   STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -ob displ
   ```
4. Act on the `RDP` value:
   - **RDP = 0xAA (level 0):** dump all 128 KB:
     ```powershell
     STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r 0x08000000 0x20000 C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full.bin
     ```
     Read it twice and compare hashes.
   - **Any other value (level 1):** flash reads are blocked. **Stop. Do not change RDP.** Lowering level 1 to level 0 triggers a mass erase, which destroys the bootloader and the application, and the bootloader is not recoverable from any download. In that case rely on §2.3 and the USB update path only.

### 2.3 Data not in flash
- Calibration EEPROM (I2C1, address 0x50) and SPI flash: read them out through the logic analyser plus existing feature reports, or with an external programmer clip. See §5 and §7.

---

## 3. STM32 programming and debugging tools

| Tool | Use |
|---|---|
| ST-LINK V3MINIE or V2 (genuine preferred; clones mostly work for SWD) | SWD read, debug, flash |
| STM32CubeProgrammer (GUI + `STM32_Programmer_CLI`) | Option bytes, read and write flash, the F072 **ROM system bootloader** (USB DFU 0483:DF11 when BOOT0 is high) |
| OpenOCD (xPack) + VS Code Cortex-Debug | Breakpoints and live RAM view, e.g. `g_panel` at `0x20001884` |
| arm-none-eabi-gcc / objcopy | Build patches and diagnostic code; convert bin ↔ hex |

OpenOCD smoke test (read-only halt and inspect):
```powershell
openocd -f interface/stlink.cfg -f target/stm32f0x.cfg -c "init; reset halt; mdw 0x0800C000 8; resume; shutdown"
```

Cortex-Debug `launch.json` entry:
```json
{ "name": "CV1 attach", "type": "cortex-debug", "request": "attach", "servertype": "openocd",
  "configFiles": ["interface/stlink.cfg", "target/stm32f0x.cfg"],
  "executable": "", "device": "STM32F072VB" }
```
Use **attach**, not launch, so the debugger does not reflash or reset the board.

The F072 has a built-in ROM bootloader: BOOT0 high at reset gives USB DFU. It is independent of flash contents, so it is the last-resort recovery path, if BOOT0 is reachable on this board. **Not yet confirmed**: whether BOOT0 is strapped hard low.

---

## 4. Binary inspection tools

| Tool | Setup for this image |
|---|---|
| **Ghidra** | New project → Import file → Format "Raw Binary" → Language `ARM:LE:32:Cortex` → Options: Base address `0x0800C000`. Add memory blocks SRAM `0x20000000` (16 KB) and peripherals `0x40000000`. Then apply an STM32F072 SVD with the SVD-Loader script for peripheral names. |
| `firmware-map/tools/thumbdis.py` | Already written: `python thumbdis.py image.bin 0800C000 out.txt 20` |
| `firmware-map/tools/emu.py` (Unicorn) | Runs single functions with I2C, GPIO and delay stubs. Use it to test patches before flashing. |
| `firmware-map/CV1_HMD_firmware_map.md` | Function, address and structure map to cross-reference in Ghidra |
| Hex editor (HxD, `winget install -e --id MHNexus.HxD`) | Quick diffs between EVT and CV1 images |

---

## 5. I2C communication tools

There are two buses. The bridge is on **I2C2: PB10 = SCL, PB11 = SDA**, at 400 kHz, address 0x0F. The EEPROM (0x50), sensor (0x39) and USB hub (0x60) are on I2C1 (PB6/PB7).

| Method | Tool | Mode |
|---|---|---|
| **Passive sniffing (start here)** | Logic analyser (Saleae, or a cheap FX2 board) + PulseView with the I2C decoder | Read-only. Captures every bridge register write at boot and at runtime. |
| **Through the STM32 (no wiring)** | Python `hidapi` → HID feature report 0x17 (raw bridge register read/write; format in `tc358870_config_interface.md` §1.4) | Live access with the stock firmware |
| Direct master injection | Bus Pirate / FT232H / CH341A on I2C2 | **Avoid while the STM32 runs.** Two masters on one bus collide. Use it only with the STM32 held in reset, and even then the bridge may need the STM32's power sequence. |

Find the HMD's HID interface once it is plugged in:
```powershell
Get-PnpDevice -PresentOnly | Where-Object InstanceId -match 'VID_2833&PID_0031'
```
The PID 0x0031 for the CV1 HMD is from community sources; it is not checked on this PC because the HMD was not connected. Stop the Oculus service before opening the device, then restart it when finished:
```powershell
Stop-Service OVRService
```
```powershell
Start-Service OVRService
```

---

## 6. Hardware measurement equipment

| Priority | Item | Why |
|---|---|---|
| Must | ST-LINK V2/V3 + fine wires / pogo pins + Kapton tape | SWD backup and debug |
| Must | Logic analyser, ≥ 8 channels, ≥ 24 MS/s | I2C2/I2C1 decode, TE, INT, HPD, reset lines |
| Must | Multimeter with continuity | Finding pads, checking rails |
| Must | Bench PSU with current limit, or a USB power meter | Catch shorts and power-sequence faults |
| Should | Oscilloscope, 4 ch, ≥ 200 MHz | TE period and skew, power-up ramps, INT timing |
| Should | Frequency counter (or the scope's counter) | Refresh to ppm |
| Should | SOIC-8 clip + CH341A/FT232H | Offline EEPROM and SPI-flash backup |
| Nice | HDMI timing analyser / pass-through | True source pixel clock and porches |
| Nice | ≥ 2.5 GHz scope + D-PHY probes, or a DSI analyser | Lane rate, HS/LP. Expensive; only if DSI faults appear. |
| Nice | Spare CV1 headset | First target for every write |

Opening the CV1: the face foam and the clip-on front plastic come off. The main board sits behind the front IR LED shell, which is glued. Expect to damage clips.

---

## 7. Backup and recovery procedure

Do every step and verify every hash before any write.

1. **Package images.** Copy `firmware.zip` and its MD5 list to two places: the project and an external drive. Done in §2.1.
2. **Full STM32 flash** over SWD (§2.2, only if RDP is level 0). Store `stm32_full.bin` with its SHA-256. Check that bytes `0x0800C000+` match the package image apart from any layout padding; that confirms the dump.
3. **Option bytes.** Save the text output of `-ob displ`. Never write option bytes.
4. **Calibration EEPROM (0x50) and SPI flash.**
   - Preferred: read them in place with a SOIC clip and CH341A/FT232H, with the headset unpowered.
   - Alternative: a full logic-analyser capture of a cold boot, since the firmware reads the calibration over I2C1 at start-up.
   - Save the raw dumps and their hashes.
5. **Bridge state snapshot.** With the headset running, read the bridge registers over report 0x17 (reads only), plus the boot-time I2C2 capture. That is the reference for every later comparison.
6. **Store all of it** in `backup\` with a `SHA256SUMS` file, plus one off-machine copy:
   ```powershell
   Get-ChildItem C:\Users\keato\Desktop\cv1direct-driver\backup -File | Get-FileHash -Algorithm SHA256 | Format-Table Hash, Path -AutoSize | Out-File C:\Users\keato\Desktop\cv1direct-driver\backup\SHA256SUMS.txt
   ```

Recovery ladder, least invasive first:

| Symptom | Recovery |
|---|---|
| Bad live register write (report 0x17) | Unplug and replug the headset; stock init re-runs |
| Bad application image, bootloader intact | Oculus app firmware update re-flashes the stock app (bcd 0709); or flash the backup app region over SWD at 0x0800C000 |
| Bootloader damaged | Write `stm32_full.bin` over SWD. This is only possible if step 2 succeeded. |
| SWD locked / no backup | F072 ROM DFU via BOOT0, *if* reachable. Without a bootloader backup, the Oculus USB update path will not work again. |
| Calibration corrupted | Write the EEPROM / SPI dump back with a clip programmer |

Hard rules:
- Never change RDP or option bytes.
- Never erase or write 0x08000000–0x0800BFFF.
- Never use mass erase.
- Test every write on a spare headset first. A forum report says HID display writes bricked a Rift.

---

## 8. Suggested project layout
```
cv1direct-driver/
  fw-orig/        unzipped Oculus package (read-only reference)
  backup/         stm32_full.bin, eeprom.bin, spiflash.bin, ob.txt, captures, SHA256SUMS.txt
  firmware-map/   analysis docs + tools (existing)
  patches/        source for any STM32 patch, linker script at free flash after the image
  host/           Python hidapi tools (report 0x17 poller, register dumper)
```
