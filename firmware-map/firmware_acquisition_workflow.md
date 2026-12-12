# Safe firmware acquisition workflow: STM32F072VB display controller (CV1 HMD)

Scope: your own headset only. Every step below is a **read**. Nothing here writes flash, option bytes or the external SPI flash.

> **Never do these during acquisition:**
> - `-e` (erase), `-w` / `-d` (write/download), `-ob` with arguments (option-byte change).
> - Changing RDP. Going from level 1 to level 0 mass-erases the chip, including the bootloader that no download replaces.
> - SPI-flash erase or write: feature report 0x23 ops `0x03` / `0xCC`.

---

## 1. Identify the microcontroller

1. **Visual.** Read the package marking. Expect `STM32F072VBT6` (LQFP100). `V` means 100 pins, `B` means 128 KB flash, `T6` means LQFP, −40…85 °C. Photograph the marking.
2. **SWD connect without reset.** Hot-plug, so the running code is not disturbed:
   ```powershell
   STM32_Programmer_CLI -c port=SWD mode=HOTPLUG
   ```
   The banner prints Device ID, revision, flash size and the bootloader version.
3. **Confirm from silicon registers.** These are readable even at RDP level 1:

   | Register | Address | Expect |
   |---|---|---|
   | DBGMCU_IDCODE | `0x40015800` | DEV_ID [11:0] = `0x448` (STM32F07x); REV_ID [31:16] |
   | Flash size | `0x1FFFF7CC` (u16, KB) | `0x0080` = 128 KB |
   | Unique ID | `0x1FFFF7AC` (96-bit) | Record it. It names your backup set. |
   | Option bytes | `0x1FFFF800` | RDP byte: `0xAA` = level 0 |

   ```powershell
   openocd -f interface/stlink.cfg -f target/stm32f0x.cfg -c "init; mdw 0x40015800 1; mdh 0x1FFFF7CC 1; mdw 0x1FFFF7AC 3; mdw 0x1FFFF800 4; shutdown"
   ```
   The target config may still halt the core briefly; HOTPLUG in CubeProgrammer does not.

## 2. Determine the flash configuration

| Item | Value | Source |
|---|---|---|
| Main flash | 128 KB at `0x08000000`, **2 KB pages** (64 pages) | F072 reference manual |
| System memory (ST ROM bootloader, USB DFU) | `0x1FFFC800`, read-only | RM |
| Option bytes | `0x1FFFF800`: RDP, USER, DATA0/1, WRP0–3 | RM |
| `0x08000000–0x08007FFF` | Oculus bootloader (32 KB). **Only exists on the chip.** | inferred |
| `0x08008000–0x0800BFFF` | Probably the USB-hub configuration image. The app references `0x08008000` next to "USB HUB image not found". | FW, inferred |
| `0x0800C000–` | Main application = package image (77,820 B incl. 0x20 header) | FW |
| SRAM | 16 KB at `0x20000000`. Vectors are copied here (the M0 has no VTOR). | FW |

Record the protection state:
```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -ob displ | Out-File C:\Users\keato\Desktop\cv1direct-driver\backup\option_bytes.txt
```

| RDP | Meaning | Action |
|---|---|---|
| `0xAA` level 0 | Flash readable over SWD | Go to §3 |
| anything else, level 1 | Flash reads blocked while a debugger is attached | **Stop.** Do not regress. Use the package image (§3.4) as your only app copy. |
| `0xCC` level 2 | SWD permanently disabled | You will not get a connection at all. Package image only. |

Also note the WRP bits. Write-protected pages mark what Oculus considered the bootloader.

## 3. Obtain the backup (RDP level 0 only)

### 3.1 Full flash, twice
```powershell
New-Item -ItemType Directory -Force C:\Users\keato\Desktop\cv1direct-driver\backup
```
```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r 0x08000000 0x20000 C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full_a.bin
```
```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r 0x08000000 0x20000 C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full_b.bin
```

### 3.2 Small regions worth keeping separately
```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r 0x1FFFF7AC 12 C:\Users\keato\Desktop\cv1direct-driver\backup\uid.bin
```
```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r 0x1FFFF800 16 C:\Users\keato\Desktop\cv1direct-driver\backup\option_bytes.bin
```

### 3.3 Verify
1. The two reads must be identical:
   ```powershell
   Get-FileHash C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full_*.bin -Algorithm SHA256
   ```
   A mismatch means wiring or noise. Lower the SWD frequency (`freq=1000`) and read again.
2. **The application region must equal the Oculus package byte-for-byte.** This proves the dump is correct and the headset runs the stock app:
   ```powershell
   python -I -c "import sys;a=open(sys.argv[1],'rb').read()[0xC000:];p=open(sys.argv[2],'rb').read();print('APP MATCH' if a[:len(p)]==p else 'APP DIFFERS')" C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full_a.bin C:\Users\keato\Desktop\cv1direct-driver\fw-orig\firmware\firmware\cv1\hmd_stm\CV1_HMD_Main_Application.2018-06-27_392eb91495.bin
   ```
   - `APP DIFFERS`: the headset runs another version. Keep the dump as the authoritative copy and note the difference.
3. Run the suitability checker (§5):
   ```powershell
   python -I C:\Users\keato\Desktop\cv1direct-driver\firmware-map\tools\check_image.py C:\Users\keato\Desktop\cv1direct-driver\backup\stm32_full_a.bin --full
   ```

### 3.4 No SWD access (or RDP level 1)
The package image in `firmware.zip` is the authoritative app copy. Its md5 `351718c9e0f4f2c59147f8f6e2451316` is published in the zip's `.metadata`. The bootloader stays unbacked-up. Accept that, and never touch it.

## 4. Preserve the original

1. Make the originals read-only. Do analysis and patches only on copies:
   ```powershell
   Get-ChildItem C:\Users\keato\Desktop\cv1direct-driver\backup -File | ForEach-Object { $_.IsReadOnly = $true }
   ```
2. Write the manifest:
   ```powershell
   Get-ChildItem C:\Users\keato\Desktop\cv1direct-driver\backup -File | Get-FileHash -Algorithm SHA256 | Format-Table Hash, Path -AutoSize | Out-File C:\Users\keato\Desktop\cv1direct-driver\backup\SHA256SUMS.txt
   ```
3. Add a `README.txt` recording:
   - MCU marking photo and UID.
   - RDP / WRP / USER option values.
   - CubeProgrammer version and SWD frequency.
   - Date, headset serial (from the label), and the APP MATCH result.
4. Keep two copies off this PC, such as an external drive and private cloud. Re-hash them after copying.

---

## 5. Is there display configuration in external SPI flash?

### 5.1 What the firmware shows (static analysis, done)
- **The SPI1 device is not flash.** Driver `0x0801737C/0x0801753C` is used by functions `0x0800D528/D590/D5E8`. They use register-style transfers: address|0x80 = read, address&0x7F = write, with two chip-selects. That is the IMU, used by sync task `0x0800D788`.
- **The SPI2 device is a SPI NOR flash.** Its client functions `0x0801158C–0x080117A0` are called only from task T1 `0x08010A80` (USB hub / radio / host task). Evidence:
  - Opcodes `0x05` RDSR, `0x06` WREN, `0x90` read ID, `0x60` chip erase, `0xD8` block erase, `0x03` read.
  - 24-bit addresses, max `0x00FFFF00`.
  - Strings: "SPI flash WEL set failed", "SPI Flash read address page fault", "SPI Flash write address page fault".
- **Host access:** SET feature report **0x23**, handled at `0x080103CC`. The op byte is report byte 3:
  - `0x01` set address: 24-bit at bytes 5–7, must be 64-byte aligned; otherwise assert "SPIFLASH address is invalid".
  - `0x03` write 64 bytes from byte 5.
  - `0xCC` erase.
  - Read is presumably op `0x02` followed by GET 0x23 (`0x0800F976`). **Unverified.**
- **The display path never touches SPI2.** Display init `0x0800E24C`, the display task and the panel driver take everything from internal flash:
  - panel timing table (`0x0801D770`)
  - DCS init tables (`0x0801D56D/0x0801D5ED`)
  - runtime-built EDID
- **Conclusion for this firmware build:** the SPI flash is a host-managed data store. No display configuration is loaded from it at boot. Its contents are unknown until dumped. The PC runtime could keep display-related calibration there, but the HMD firmware itself does not use it.

### 5.2 Physical identification
1. Find an 8-pin SOIC/WSON/USON package near the STM32. Typical markings: Winbond `25Q…`, Macronix `MX25…`, GigaDevice `GD25…`.
2. Confirm with continuity that its CLK/DO/DI reach STM32 SPI2 pins. On the F072 the defaults are PB13 SCK, PB14 MISO, PB15 MOSI, with CS on some GPIO. These pins are **not yet confirmed** for this board.
3. The marking gives the size (e.g. `25Q80` = 1 MB). The firmware's 24-bit limit allows up to 16 MB.

### 5.3 Reading it safely
| Method | Risk | Notes |
|---|---|---|
| **SOIC clip + CH341A/FT232H with `flashrom -p ch341a_spi -r spi.bin`**, board unpowered, **STM32 held in reset** (NRST tied to GND) | Low | The clip powers the flash and may back-power the board. Hold the STM32 in reset so it does not drive the bus. Read twice and compare hashes. Use a 3.3 V programmer only; check the flash VCC first. |
| Logic analyser on SPI2 during boot and normal use | None | Shows *whether and when* the flash is accessed. Expect no access during display bring-up. |
| HID report 0x23 (op 01, then the read op, then GET 0x23) | Medium | The read op is not verified, and a wrong op byte could erase or write. Verify the GET path statically before using it. |

### 5.4 Analysing the dump for display data
Search the dump for:
- **EDID header** `00 FF FF FF FF FF FF 00`, plus "OVR" / "Rift".
- **Timing values:** u16 LE `70 08` (2160), `B0 04` (1200), `C0 08` (2240), `C0 05` (1472), and the pixel clock `296.76 MHz` as a u32 in Hz or kHz.
- **Panel DCS sequences:** `F0 5A 5A`, `B2 00 0E 04 B0`.
- **Readable strings** and per-region entropy. Calibration blobs look structured; images look high-entropy.
- **Erased flash:** all `0xFF` regions mean unused space.

Record which address ranges hold data in `backup\README.txt`.

---

## 6. Checklist: image ready for static analysis

`tools/check_image.py` automates the items marked *. The stock package image passes all of them; a one-bit-corrupted copy fails the CRC check.

| # | Check | Pass |
|---|---|---|
| 1 | Provenance recorded: source, date, method, MCU UID, RDP state | README present |
| 2 | Two independent reads identical (SWD dumps) | equal SHA-256 |
| 3 | * Size within flash (≤ 128 KB full / ≤ 80 KB app) | yes |
| 4 | * Not blank (not all `0x00` / `0xFF`) | yes |
| 5 | * Header CRC-32 (zlib, bytes 0x20…end, stored at +0x08) matches | stock `0xBE75529A` |
| 6 | * Initial SP inside SRAM `0x20000000–0x20004000` | stock `0x200021C8` |
| 7 | * Reset vector odd (Thumb) and inside the app | stock `0x0801A545` |
| 8 | * All 48 vectors are 0 or Thumb addresses in flash | yes |
| 9 | * Many literals pointing into flash or peripherals (not encrypted) | stock 2583 |
| 10 | * Entropy < 7.2 bits/byte | stock 6.97 |
| 11 | * Readable strings present, including "UH2D" bridge strings | stock 257 strings |
| 12 | Load base known and consistent | `0x0800C000` (header included); vectors at `+0x20` |
| 13 | App region equals the Oculus package (if a SWD dump) | APP MATCH |
| 14 | * Full dump: bootloader region populated, its vectors sane | yes |
| 15 | Disassembly sanity: reset handler copies .data and zeroes .bss, then calls SystemInit `0x080193F4` and main `0x0800C0E4` | matches the firmware map |
| 16 | Working copy separate from the read-only original | yes |

Run it:
```powershell
python -I C:\Users\keato\Desktop\cv1direct-driver\firmware-map\tools\check_image.py C:\Users\keato\Desktop\cv1direct-driver\fw-orig\firmware\firmware\cv1\hmd_stm\CV1_HMD_Main_Application.2018-06-27_392eb91495.bin
```
