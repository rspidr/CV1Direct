"""Static-analysis suitability checks for STM32F072 CV1 HMD images.

Usage:
  python check_image.py app.bin            # Oculus package image (header + code, loads at 0x0800C000)
  python check_image.py full.bin --full    # 128 KB SWD dump starting at 0x08000000
Exit code 0 = all hard checks pass.
"""
import hashlib, math, re, struct, sys, zlib

FLASH, FLASH_END = 0x08000000, 0x08020000      # F072VB: 128 KB
SRAM, SRAM_END = 0x20000000, 0x20004000         # 16 KB
APP_BASE, VT_OFF = 0x0800C000, 0x20
STOCK_MD5 = "351718c9e0f4f2c59147f8f6e2451316"


def entropy(b):
    if not b:
        return 0.0
    c = [0] * 256
    for x in b:
        c[x] += 1
    return -sum(n / len(b) * math.log2(n / len(b)) for n in c if n)


def check(data, full):
    res = []
    ok = lambda name, cond, info="": res.append((bool(cond), name, info))
    app = data[APP_BASE - FLASH:] if full else data
    app = app.rstrip(b"\xff") if full else app   # shortcut: trailing erased flash dropped; assumes app has no 0xFF tail

    ok("size fits flash", len(data) <= FLASH_END - (FLASH if full else APP_BASE), f"{len(data)} B")
    ok("not blank", any(b not in (0x00, 0xFF) for b in app[:4096]))

    # header CRC-32 (zlib) at +0x08 over bytes 0x20..end of image
    hdr = struct.unpack_from("<I", app, 8)[0]
    if full:
        # shortcut: full dump has no length field known; scan for the end where CRC matches
        crc_ok = any(zlib.crc32(app[0x20:n]) == hdr for n in range(len(app), max(0x20, len(app) - 4096), -4))
    else:
        crc_ok = zlib.crc32(app[0x20:]) == hdr
    ok("header CRC-32 matches", crc_ok, f"hdr=0x{hdr:08X}")

    sp, rst = struct.unpack_from("<II", app, VT_OFF)
    ok("initial SP in SRAM", SRAM < sp <= SRAM_END, f"0x{sp:08X}")
    ok("reset vector Thumb + in app", rst & 1 and APP_BASE <= rst < FLASH_END, f"0x{rst:08X}")
    vecs = struct.unpack_from("<46I", app, VT_OFF + 8)   # F072: 16 system + 32 IRQ, minus SP/reset
    bad = [i for i, v in enumerate(vecs) if v and not (v & 1 and FLASH <= v < FLASH_END)]
    ok("all vectors 0 or Thumb in flash", not bad, f"bad idx {bad}" if bad else "")

    lits = sum(1 for o in range(0, len(app) - 3, 4)
               if FLASH <= struct.unpack_from("<I", app, o)[0] < FLASH_END
               or 0x40000000 <= struct.unpack_from("<I", app, o)[0] < 0x48002000)
    ok("flash/peripheral literals present (not encrypted)", lits > len(app) // 200, f"{lits}")
    e = entropy(app)
    ok("entropy < 7.2 bits/byte (not encrypted/compressed)", e < 7.2, f"{e:.2f}")
    strs = re.findall(rb"[ -~]{8,}", app)
    ok("readable strings present", len(strs) > 50, f"{len(strs)}")
    ok("TC358870 driver strings present", b"UH2D" in app)

    if full:
        boot = data[:APP_BASE - FLASH]
        ok("bootloader region populated", any(b != 0xFF for b in boot), f"{len(boot)} B")
        bsp, brst = struct.unpack_from("<II", boot, 0)
        ok("bootloader vectors sane", SRAM < bsp <= SRAM_END and brst & 1 and FLASH <= brst < APP_BASE,
           f"SP 0x{bsp:08X} RST 0x{brst:08X}")
    return res


def main():
    path, full = sys.argv[1], "--full" in sys.argv
    data = open(path, "rb").read()
    print(f"{path}\n  md5    {hashlib.md5(data).hexdigest()}"
          f"{'  (stock package image)' if hashlib.md5(data).hexdigest() == STOCK_MD5 else ''}"
          f"\n  sha256 {hashlib.sha256(data).hexdigest()}")
    res = check(data, full)
    for good, name, info in res:
        print(f"  [{'PASS' if good else 'FAIL'}] {name} {info}")
    sys.exit(0 if all(r[0] for r in res) else 1)


if __name__ == "__main__":
    main()
