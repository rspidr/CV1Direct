"""Recursive-descent Thumb (ARMv6-M) disassembler for the CV1 HMD STM32F072 image.
Usage: python dis.py app.bin base out.txt
Writes a per-function listing with resolved literal-pool values and peripheral names."""
import sys, struct, re
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_MCLASS
from capstone.arm import ARM_OP_IMM, ARM_OP_MEM, ARM_REG_PC

path, base, out = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
VT = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0
data = open(path, 'rb').read()
end = base + len(data)
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)
md.detail = True

PERIPH = {
    0x40000000: 'TIM2', 0x40000400: 'TIM3', 0x40001000: 'TIM6', 0x40001400: 'TIM7',
    0x40002000: 'TIM14', 0x40002800: 'RTC', 0x40002C00: 'WWDG', 0x40003000: 'IWDG',
    0x40003800: 'SPI2', 0x40004400: 'USART2', 0x40004800: 'USART3', 0x40004C00: 'USART4',
    0x40005400: 'I2C1', 0x40005800: 'I2C2', 0x40005C00: 'USB', 0x40006000: 'USB_SRAM',
    0x40006400: 'CAN', 0x40006C00: 'CRS', 0x40007000: 'PWR', 0x40007400: 'DAC',
    0x40007800: 'CEC', 0x40010000: 'SYSCFG', 0x40010400: 'EXTI', 0x40012400: 'ADC',
    0x40012C00: 'TIM1', 0x40013000: 'SPI1', 0x40013800: 'USART1', 0x40014000: 'TIM15',
    0x40014400: 'TIM16', 0x40014800: 'TIM17', 0x40015800: 'DBGMCU', 0x40020000: 'DMA1',
    0x40021000: 'RCC', 0x40022000: 'FLASH', 0x40023000: 'CRC', 0x40024000: 'TSC',
    0x48000000: 'GPIOA', 0x48000400: 'GPIOB', 0x48000800: 'GPIOC', 0x48000C00: 'GPIOD',
    0x48001000: 'GPIOE', 0x48001400: 'GPIOF', 0xE000E000: 'SCS', 0xE000E010: 'SysTick',
    0xE000E100: 'NVIC', 0xE000ED00: 'SCB', 0x1FFFF7AC: 'UID', 0x1FFFF800: 'OB',
}

def pname(v):
    for b, n in PERIPH.items():
        if b <= v < b + 0x400:
            return f'{n}+0x{v-b:X}'
    if 0x20000000 <= v < 0x20004000:
        return f'SRAM'
    if base <= v < end:
        return 'FLASH'
    return None

def u32(a):
    o = a - base
    return struct.unpack_from('<I', data, o)[0] if 0 <= o <= len(data) - 4 else None

funcs = set(); code = {}; literals = {}; calls = {}
work = []
# vector table: 48 words (16 sys + 32 IRQ)
vec_names = ['SP', 'Reset', 'NMI', 'HardFault'] + [f'RES{i}' for i in range(4, 11)] + ['SVC', 'RES12', 'RES13', 'PendSV', 'SysTick'] + \
    ['WWDG', 'PVD_VDDIO2', 'RTC', 'FLASH', 'RCC_CRS', 'EXTI0_1', 'EXTI2_3', 'EXTI4_15', 'TSC', 'DMA1_Ch1', 'DMA1_Ch2_3', 'DMA1_Ch4_7',
     'ADC_COMP', 'TIM1_BRK_UP', 'TIM1_CC', 'TIM2', 'TIM3', 'TIM6_DAC', 'TIM7', 'TIM14', 'TIM15', 'TIM16', 'TIM17', 'I2C1', 'I2C2',
     'SPI1', 'SPI2', 'USART1', 'USART2', 'USART3_4', 'CEC_CAN', 'USB']
vectors = {}
for i, n in enumerate(vec_names):
    v = u32(base + VT + 4 * i)
    if i and v and base <= v < end:
        vectors.setdefault(v & ~1, []).append(n)
        work.append(v & ~1)
funcs.update(work)

def walk(start):
    stack = [start]
    while stack:
        a = stack.pop()
        while base <= a < end and a not in code:
            o = a - base
            ins = next(md.disasm(data[o:o + 4], a), None)
            if ins is None:
                break
            code[a] = ins
            m = ins.mnemonic
            # literal load
            if m.startswith('ldr') and len(ins.operands) == 2 and ins.operands[1].type == ARM_OP_MEM and ins.operands[1].mem.base == ARM_REG_PC:
                la = ((a + 4) & ~3) + ins.operands[1].mem.disp
                literals[la] = u32(la)
            if m == 'bl':
                t = ins.operands[0].imm
                funcs.add(t); calls.setdefault(a, t); work.append(t)
            elif m == 'b':
                stack.append(ins.operands[0].imm); break
            elif m.startswith('b') and m[1:3] in ('eq', 'ne', 'cs', 'hs', 'cc', 'lo', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le') and ins.operands and ins.operands[0].type == ARM_OP_IMM:
                stack.append(ins.operands[0].imm)
            elif m in ('bx', 'blx') and m == 'bx':
                break
            elif m == 'pop' and 'pc' in ins.op_str:
                break
            elif m in ('udf', 'bkpt'):
                break
            a += ins.size

while work:
    f = work.pop()
    if f not in code:
        walk(f)

# second pass: linear scan for push {..., lr} prologues not reached (indirect calls / fn-ptr tables)
for o in range(0, len(data) - 1, 2):
    a = base + o
    if a in code or a in literals or (a - 2) in literals:
        continue
    hw = struct.unpack_from('<H', data, o)[0]
    if (hw & 0xFF00) == 0xB500:  # push {.., lr}
        funcs.add(a); walk(a)
        while work:
            f = work.pop()
            if f not in code:
                walk(f)
# function pointers held in literal pools
for la, v in list(literals.items()):
    if v and v & 1 and base <= v < end and (v & ~1) in code:
        funcs.add(v & ~1)

fl = sorted(funcs)
callers = {}
for s, t in calls.items():
    callers.setdefault(t, []).append(s)

def owner(a):
    import bisect
    i = bisect.bisect_right(fl, a) - 1
    return fl[i] if i >= 0 else None

with open(out, 'w') as fo:
    for a in sorted(code):
        if a in funcs:
            nm = ' '.join(vectors.get(a, []))
            cl = ','.join(f'{owner(c):08X}' for c in callers.get(a, [])[:12] if owner(c))
            fo.write(f'\n;==== FUN_{a:08X} {nm}  callers:[{cl}] ncallers={len(callers.get(a, []))}\n')
        ins = code[a]
        cmt = ''
        if ins.mnemonic.startswith('ldr') and len(ins.operands) == 2 and ins.operands[1].type == ARM_OP_MEM and ins.operands[1].mem.base == ARM_REG_PC:
            la = ((a + 4) & ~3) + ins.operands[1].mem.disp
            v = literals.get(la)
            if v is not None:
                p = pname(v)
                cmt = f'  ; =0x{v:08X}' + (f' {p}' if p else '')
        if ins.mnemonic == 'bl':
            cmt = f'  ; FUN_{ins.operands[0].imm:08X}'
        fo.write(f'{a:08X}: {ins.mnemonic:8s} {ins.op_str}{cmt}\n')

print('functions', len(fl), 'insns', len(code), 'literals', len(literals))
with open(out + '.funcs', 'w') as fo:
    for f in fl:
        fo.write(f'{f:08X} {len(callers.get(f, []))} {" ".join(vectors.get(f, []))}\n')
