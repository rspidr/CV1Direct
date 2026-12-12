# Ghidra script: label the CV1 HMD STM32F072 app (CV1_HMD_Main_Application.2018-06-27_392eb91495.bin).
# Import first as Raw Binary, language ARM:LE:32:Cortex, base address 0x0800C000.
# Run from Script Manager (Jython or PyGhidra). Safe to re-run.
# @category CV1
from ghidra.program.model.symbol import SourceType
from ghidra.program.model.data import DWordDataType, ArrayDataType, ByteDataType

# (address, name, confidence, comment)
FUNCS = [
    (0x0801A544, "Reset_Handler", "H", "copies .data 0x0801EB44->0x20000100 (0x4B8), zeroes bss, calls SystemInit, main"),
    (0x080193F4, "SystemInit_clock", "H", "HSE 16 MHz x3 PLL = 48 MHz, FLASH_ACR=0x11, RCC 0x40021000"),
    (0x0800C0E4, "main", "H", "HW init (GPIO, I2C, SPI, USB), vectors->SRAM, os_task_add x6, scheduler"),
    (0x0801A5A8, "Default_Handler", "H", "b . loop for unused IRQs"),
    (0x0801A5C2, "HardFault_Handler", "H", ""),
    (0x08012BA0, "NMI_Handler", "M", ""),
    (0x0801A4C8, "SVC_Handler", "H", "RTOS"),
    (0x0801A4DC, "PendSV_Handler", "H", "RTOS context switch"),
    (0x0801A4F0, "SysTick_Handler", "H", "RTOS tick"),
    (0x080179C4, "i2c_init", "H", "I2C1 0x40005400 + I2C2 0x40005800, TIMINGR 400 kHz; called from main"),
    (0x08019704, "rcc_periph_clk_enable", "M", "RCC helper used by i2c_init"),
    (0x08017678, "i2c_master_xfer", "H", "low-level I2C1/I2C2 transfer"),
    (0x080177CC, "i2c_master_read", "H", ""),
    (0x08017A98, "i2c_write", "H", ""),
    (0x08017AA4, "i2c_read", "H", ""),
    (0x08017A70, "i2c_bus_lock", "H", "mutex table 0x20001C90"),
    (0x08017A84, "i2c_bus_unlock", "H", ""),
    (0x080179B0, "I2C1_IRQHandler", "H", "vector IRQ23"),
    (0x080179BA, "I2C2_IRQHandler", "H", "vector IRQ24"),
    (0x08012508, "tc_write", "H", "TC358870 reg write (reg16, len, val) @ I2C2 addr 0x0F"),
    (0x080124E0, "tc_read", "H", "TC358870 reg read"),
    (0x08012568, "tc_dsi_cmdq_push", "H", "polls 0x0502 bit1, writes DCSCMD_Q 0x0504"),
    (0x080126F4, "tc_dsi_write", "H", "mode 1 generic/long, 2 DCS short; 'UH2D mipi write unknown mode'"),
    (0x08012808, "tc_dsi_read_panel_id", "H", "DCS 0xDB via bridge; 'UH2D mipi_read error.N'"),
    (0x0800EBD0, "task_display", "H", "power seq @0x0800ECC0, HDMI-RX init (..0x854A INIT_END @0x0800EF1A), refresh classify @0x0800F12C"),
    (0x0800E24C, "tc_dsi_init", "H", "SysCtl, DSI0/DSI1 PLL+PHY, splitter, ConfCtl0=7, waits 0x8520&0x90, panel init (emulated)"),
    (0x08012A0C, "panel_get_timing", "H", "returns 2160x1200 H 8/32/40 V 50/2/220 296.76 MHz entry"),
    (0x0800EA4C, "panel_select", "M", "picks g_panel descriptor from panel ID"),
    (0x08011BDC, "panel_v3_init", "H", "DCS F0/F1 unlock ... 11, 120 ms ... 29 display on"),
    (0x08011D0C, "panel_v3_deinit", "H", "vtable"),
    (0x08011D40, "panel_v3_shutter", "H", "vtable"),
    (0x08011DC8, "panel_v3_brightness", "H", "vtable"),
    (0x08011E08, "panel_v3_pentile", "H", "vtable"),
    (0x08011B48, "panel_dcs_table_send", "M", "walks DCS table 0x0801D56D"),
    (0x0801189C, "panel_v2_init", "H", "vtable 0x0801D74C"),
    (0x08011EF8, "panel_v5_init", "H", "vtable 0x0801D7DC"),
    (0x08012B60, "assert_fail", "H", "assert(cond, msg): logs string, error path"),
    (0x0801331C, "delay_ms", "H", ""),
    (0x08015FAC, "gpio_write", "H", "pin id = (port 0xA..0xF)<<8 | pin, e.g. 0x0E03 = PE3"),
    (0x0801602C, "gpio_config", "H", ""),
    (0x0800FACC, "hid_feature_set", "H", "switch on report ID; 0x17 UH2D raw/panel, 0x23 SPI flash"),
    (0x0800F560, "hid_feature_get", "H", "switch on report ID"),
    (0x0800E8A4, "uh2d_raw_set", "H", "report 0x17 mailbox 0x20001238"),
    (0x0800E8E0, "uh2d_raw_get_req", "H", ""),
    (0x0801A604, "__gnu_thumb1_case_uhi", "H", "switch helper: u16 offset table follows the BL"),
    (0x08010A80, "task_usb_hub_nrf", "M", "T1: USB hub @I2C1 0x60, nRF, SPI flash"),
    (0x0800D788, "task_imu_sync", "M", "T0: IMU over SPI1"),
    (0x0800DFA4, "task_ir_led", "M", ""),
    (0x0800D184, "task_eeprom", "M", "I2C1 0x50 calibration"),
    (0x0800C638, "task_sensor_0x39", "M", ""),
    (0x0801737C, "spi_init", "M", "SPI1 0x40013000, SPI2 0x40003800"),
    (0x080175B4, "spi1_xfer", "M", "IMU"),
    (0x080175E8, "spi2_xfer", "M", "SPI NOR flash"),
]

DATA = [
    (0x0800C000, "image_header", 8, "0x20-byte header; +0x08 = CRC-32 of bytes 0x20..EOF"),
    (0x0800C020, "vector_table", 48, "48 DWORD vectors (16 system + 32 IRQ)"),
    (0x0801D56D, "panel_dcs_table_a", 0, "DCS init table (len, cmd, params...)"),
    (0x0801D5ED, "panel_dcs_table_b", 0, "DCS init table"),
    (0x0801D74C, "panel_desc_v2", 9, "{ver, init, deinit, shutter, brightness, pentile, num_timings, get_size, get_timing}"),
    (0x0801D770, "panel_desc_v3", 9, ""),
    (0x0801D794, "panel_desc_v4", 9, ""),
    (0x0801D7B8, "panel_desc_v5a", 9, ""),
    (0x0801D7DC, "panel_desc_v5", 9, ""),
    (0x0801EB44, "data_init_image", 0, ".data initialiser copied to 0x20000100 (0x4B8 B)"),
]

RAM = [(0x20001884, "g_panel"), (0x20001238, "uh2d_mailbox"), (0x20001C90, "i2c_mutex_table")]

st = currentProgram.getSymbolTable()
listing = currentProgram.getListing()


def label(a, name):
    st.createLabel(a, name, SourceType.USER_DEFINED).setPrimary()


for addr, name, conf, cmt in FUNCS:
    a = toAddr(addr)
    disassemble(a)
    f = getFunctionAt(a) or createFunction(a, name)
    if f:
        f.setName(name, SourceType.USER_DEFINED)
    else:
        label(a, name)
    setPlateComment(a, "[%s] %s" % ({"H": "HIGH", "M": "MEDIUM", "L": "LOW"}[conf], cmt))

for addr, name, ndw, cmt in DATA:
    a = toAddr(addr)
    label(a, name)
    setPlateComment(a, cmt)
    if ndw:
        listing.clearCodeUnits(a, a.add(ndw * 4 - 1), False)
        listing.createData(a, ArrayDataType(DWordDataType.dataType, ndw, 4))

for addr, name in RAM:
    a = toAddr(addr)
    if getMemoryBlock(a):
        label(a, name)
    else:
        print("no SRAM block for %s; add 0x20000000 len 0x4000 in Memory Map" % name)

print("CV1 labels applied: %d functions, %d data items" % (len(FUNCS), len(DATA)))
