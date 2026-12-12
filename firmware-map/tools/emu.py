"""Emulate one firmware function with Unicorn and log calls to known HW helpers.
Usage: python emu.py image.bin FUNC_HEX [refresh]"""
import sys, struct
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED
from unicorn.arm_const import *

img = open(sys.argv[1], 'rb').read()
FUNC = int(sys.argv[2], 16)
B = 0x0800C000
uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
uc.mem_map(0x08000000, 0x40000)
uc.mem_write(B, img)
uc.mem_map(0x20000000, 0x10000)
# .data init
uc.mem_write(0x20000100, img[0x0801EB44 - B:0x0801EB44 - B + 0x4B8])
uc.mem_map(0x40000000, 0x30000)
uc.mem_map(0x48000000, 0x2000)
uc.mem_map(0xE0000000, 0x100000)
uc.mem_write(0x20001884, struct.pack('<I', 0x0801D770))  # g_panel = production panel v3
uc.mem_write(0x20001238 + 0x20, bytes([90]))  # requested refresh
RET = 0x0801FF00  # magic return addr (inside mapped flash, outside image)
r = lambda n: uc.reg_read(n)

def ret(val=None):
    if val is not None:
        uc.reg_write(UC_ARM_REG_R0, val)
    uc.reg_write(UC_ARM_REG_PC, r(UC_ARM_REG_LR) | 1)

REGN = {0x0000: 'ChipID', 0x0002: 'SysCtl', 0x0004: 'ConfCtl0', 0x0006: 'ConfCtl1', 0x0014: 'IntStatus', 0x0016: 'IntMask',
        0x0108: 'DSI0_DSITX_CLKEN', 0x010C: 'DSI0_PPI_CLKSEL?', 0x011C: 'DSI0_LANEENABLE?', 0x02A0: 'DSI0_MIPI_PLL_CTRL',
        0x02AC: 'DSI0_MIPI_PLL_CONF', 0x0500: 'CMD_SEL', 0x0502: 'DCSCMD_ST', 0x0504: 'DCSCMD_Q'}
log = []

from collections import Counter
HIST = Counter()
def hook(uc, addr, size, ud):
    a = addr & ~1
    HIST[a] += 1
    if HIST[a] > 50000:
        log.append(f'HOT LOOP at {a:08X}'); uc.emu_stop(); return
    if a == 0x08012508:
        reg, ln, val = r(UC_ARM_REG_R0), r(UC_ARM_REG_R1), r(UC_ARM_REG_R2)
        log.append(f'WR  0x{reg:04X} len{ln} = 0x{val:0{ln*2}X}')
        ret()
    elif a == 0x080124E0:
        reg, ln, buf = r(UC_ARM_REG_R0), r(UC_ARM_REG_R1), r(UC_ARM_REG_R2)
        v = 0x4700 if reg == 0 else (0x2 if reg == 0x502 else 0xFFFFFFFF)  # ChipID / DCS done / generic status
        if reg == 0x8520: v = 0x9F  # SYS_STATUS: TMDS + PHY + sync locked
        uc.mem_write(buf, struct.pack('<I', v)[:ln])
        log.append(f'RD  0x{reg:04X} len{ln}')
        ret()
    elif a == 0x0801331C:
        log.append(f'DELAY {r(UC_ARM_REG_R0)} ms'); ret()
    elif a == 0x08012B60:
        ret()  # assert(msg, cond)
    elif a == 0x08012568:
        dt, buf, ln = r(UC_ARM_REG_R0), r(UC_ARM_REG_R1), r(UC_ARM_REG_R2)
        log.append(f'DSI dt=0x{dt:02X} ' + bytes(uc.mem_read(buf, ln)).hex(' ')); ret(1)
    elif a in (0x08017A70, 0x08017A84):
        log.append(('I2C_LOCK' if a == 0x08017A70 else 'I2C_UNLOCK') + f' bus{r(UC_ARM_REG_R0)}'); ret()
    elif a == 0x08015FAC:
        log.append(f'GPIO_WRITE pin=0x{r(UC_ARM_REG_R0):04X} val={r(UC_ARM_REG_R1)}'); ret()
    elif a == 0x0801602C:
        log.append(f'GPIO_CFG pin=0x{r(UC_ARM_REG_R0):04X} mode=0x{r(UC_ARM_REG_R1):X} init={r(UC_ARM_REG_R2)}'); ret()
    elif a == 0x0800CA70:
        uc.mem_write(r(UC_ARM_REG_R0), b'WMHD000000000000'[:r(UC_ARM_REG_R1)]); ret()
    elif a == RET:
        uc.emu_stop()

def unm(uc, access, addr, size, value, ud):
    print(f'unmapped access {addr:08X} at pc {r(UC_ARM_REG_PC):08X}'); return False

uc.hook_add(UC_HOOK_CODE, hook)
uc.hook_add(UC_HOOK_MEM_UNMAPPED, unm)
uc.reg_write(UC_ARM_REG_SP, 0x2000F000)
uc.reg_write(UC_ARM_REG_LR, RET | 1)
STOP = RET
for i, v in enumerate(sys.argv[3:]):
    if '=' in v:
        k, x = v.split('=')
        if k == 'stop': STOP = int(x, 0)
        else: uc.reg_write({'r4': UC_ARM_REG_R4, 'r5': UC_ARM_REG_R5, 'r6': UC_ARM_REG_R6, 'r7': UC_ARM_REG_R7}[k], int(x, 0))
    else:
        uc.reg_write(UC_ARM_REG_R0 + i, int(v, 0))
try:
    uc.emu_start(FUNC | 1, STOP, count=200_000)
except Exception as e:
    print('stopped:', e, hex(r(UC_ARM_REG_PC)))
print('\n'.join(log))
print('R0 =', hex(r(UC_ARM_REG_R0)))
