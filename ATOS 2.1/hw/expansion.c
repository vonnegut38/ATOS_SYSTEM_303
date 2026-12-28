#include "hardware.h"
#include "system.h"
#include "ide.h"
#include "pci_bus.h"

static int rom_isa_read8(uint16_t port, uint8_t *value)
{
    uint16_t word;
    if (!probe_read16(ROM_ISA_ADDR(port),&word))
        return 0;
    *value=(uint8_t)(word>>8);
    return 1;
}

static int detect_rtl8019(void)
{
    uint8_t id0,id1;
    return rom_isa_read8(0x030a,&id0) && rom_isa_read8(0x030b,&id1)
        && id0==0x50u && id1==0x70u;
}

/* NetUSBee USB half, addressed like the real board (FreeMiNT netusbee):
 * read 0xFA0000+(b<<1) latches the low byte, read 0xFBC000+(b<<1) writes
 * latch|b<<8 to the ISP1160 command port, read 0xFA8000 returns the data
 * word.  (The previous version wrote the command through 0xFB0000 and could
 * never select a register on real hardware.) */
static int detect_isp1160(void)
{
    uint16_t chip_id,dummy;
    /* HCCHIPID (0x27) is read-only; selecting it does not reset or configure USB. */
    if (!probe_read16(0xfffa0000UL+(0x27u<<1),&dummy) || !probe_read16(0xfffbc000UL,&dummy))
        return 0;
    if (!probe_read16(0xfffa8000UL,&chip_id))
        return 0;
    return (chip_id&0xff00u)==0x6100u;
}

void expansions_detect(system_info_t *info)
{
    nova_detect(info);
    (void)ide_detect();                 /* TF536/Falcon IDE window, master+slave */
    info->ide_units=ide_units_present();
    info->netusbee_ethernet=(uint8_t)detect_rtl8019();
    info->netusbee_usb=(uint8_t)detect_isp1160();
    pci_bus_detect();                   /* Aramis v5 PCI option: PLX 9054 + PnP */
}
