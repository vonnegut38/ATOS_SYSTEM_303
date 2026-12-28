#include "console.h"
#include "diagnostics.h"
#include "rtc.h"
#include "system.h"
#include "fdc.h"
#include "fat12.h"
#include "isa_pnp.h"
#include "pci_bus.h"

static uint8_t fdc_sector[512];

static void line(const char *name, const char *value)
{
    console_puts(name);
    console_puts(value);
    console_putc('\n');
}

void hardware_inventory_run(void)
{
    int key;

    console_clear();
    console_puts("HARDWARE INVENTORY\n\n");
    line("COMPUTER      ", machine_name(g_system.machine_type));
    line("CPU           ", cpu_type_name(g_system.cpu_type));
    console_puts("CLOCK         ");
    if (g_system.clock_known) { console_put_u32(g_system.clock_mhz); console_puts(" MHZ\n"); }
    else { console_puts("UNKNOWN\n"); }
    console_puts("ST-RAM        "); console_put_u32(g_system.ram_bytes/1024u); console_puts(" KB\n");
    console_puts("TT/FAST-RAM   ");
    if (g_system.tt_ram_bytes) {
        console_put_u32(g_system.tt_ram_bytes/1024u); console_puts(" KB MINIMUM\n");
    } else { console_puts("NOT PRESENT\n"); }
    console_puts("VIDEO         SHIFTER / ");
    console_puts(shifter_mode_name((video_mode_t)g_system.video_mode)); console_putc('\n');
    line("NOVA ADAPTER  ",nova_adapter_name(g_system.nova_adapter));
    line("VGA CHIPSET   ",nova_chipset_name(g_system.nova_chipset));
    line("BLITTER       ", g_system.blitter_present ? "PRESENT" : "NOT PRESENT");
    line("RTC           ", rtc_type_name(g_system.rtc_type));
    line("MFP 68901     ", "PRESENT");
    line("IKBD          ", g_system.keyboard_present ? "PRESENT" : "NOT PRESENT");
    console_puts("\nNETUSBEE ETH  ");
    console_puts(g_system.netusbee_ethernet ? "RTL8019 PRESENT\n" : "NOT PRESENT\n");
    console_puts("NETUSBEE USB  ");
    console_puts(g_system.netusbee_usb ? "ISP1160 PRESENT\n" : "NOT PRESENT\n");
    console_puts("PCI           ");             /* Aramis v5 PCI option (hw/pci_bus.c) */
    if(g_pci_state==PCI_STATE_DEVICES){
        static const char h[]="0123456789ABCDEF";unsigned i,k;
        console_put_u32(g_pci_pnp.nfuncs);console_puts(" DEVICE(S) BEHIND THE PLX 9054\n");
        for(i=0;i<g_pci_pnp.nfuncs;++i){
            const pci_func_t *f=&g_pci_pnp.func[i];char t[10];int j;
            console_puts("  ");t[0]=h[(f->dev>>4)&15u];t[1]=h[f->dev&15u];t[2]='.';t[3]=h[f->fn&7u];t[4]=' ';t[5]=0;console_puts(t);
            for(j=3;j>=0;--j){t[3-j]=h[(f->vendor>>(4*j))&15u];}
            t[4]=':';t[5]=0;console_puts(t);
            for(j=3;j>=0;--j){t[3-j]=h[(f->device>>(4*j))&15u];}
            t[4]=' ';t[5]=0;console_puts(t);
            console_puts(pci_class_name(f->class_rev));
            for(k=0;k<f->nranges&&k<3u;++k){console_puts(f->range[k].is_io?" IO ":" MEM ");
                for(j=7;j>=0;--j){t[7-j]=h[(f->range[k].cpu_base>>(4*j))&15u];}
                t[8]=0;console_puts(t);}
            if(f->problem)console_puts(" NO ROOM");
            console_putc('\n');
        }
    }else console_puts(g_pci_state==PCI_STATE_EMPTY?"PLX 9054, NO CARD\n":"NO PCI OPTION\n");
    console_puts("ISA PNP       ");
    if(g_isa_pnp_state==ISA_PNP_STATE_NO_BUS||g_isa_pnp_state==ISA_PNP_STATE_NOT_RUN)console_puts("NO ISA BUS\n");
    else if(!g_isa_pnp.ncards)console_puts("VOFA BUS, NO PNP CARDS\n");
    else {
        unsigned i,k;char id[8];
        console_put_u32(g_isa_pnp.ncards);console_puts(" CARD(S) ON THE VOFA BUS, READ PORT ");
        {static const char h[]="0123456789ABCDEF";char t[4];t[0]=h[(g_isa_pnp.rd_port>>8)&15u];t[1]=h[(g_isa_pnp.rd_port>>4)&15u];t[2]=h[g_isa_pnp.rd_port&15u];t[3]=0;console_puts(t);}
        console_putc('\n');
        for(i=0;i<g_isa_pnp.ncards;++i){
            isa_pnp_id_string(g_isa_pnp.card[i].vendor,id);
            console_puts("  CARD ");console_put_u32(g_isa_pnp.card[i].csn);console_puts(" ");console_puts(id);
            console_puts(" ");console_puts(g_isa_pnp.card[i].name);console_putc('\n');
            for(k=0;k<g_isa_pnp.ndevs;++k){
                const isa_pnp_dev_t *d=&g_isa_pnp.dev[k];unsigned j;
                if(d->card!=i)continue;
                isa_pnp_id_string(d->id,id);
                console_puts("    ");console_puts(id);
                if(d->compat){char c[8];isa_pnp_id_string(d->compat,c);console_puts("/");console_puts(c);}
                console_puts(" ");console_puts(d->name);console_puts(" ");
                if(d->problem==ISA_PNP_NO_RESOURCES){console_puts("NO FREE RESOURCES\n");continue;}
                if(d->problem==ISA_PNP_NOT_ACTIVE){console_puts("DID NOT ACTIVATE\n");continue;}
                if(d->problem==ISA_PNP_UNSUPPORTED){console_puts("NOT CONFIGURABLE\n");continue;}
                console_puts("IO");
                for(j=0;j<d->nio;++j){static const char h[]="0123456789ABCDEF";char t[5];t[0]=' ';t[1]=h[(d->io[j]>>8)&15u];t[2]=h[(d->io[j]>>4)&15u];t[3]=h[d->io[j]&15u];t[4]=0;console_puts(t);}
                if(d->irq!=ISA_PNP_NONE){console_puts(" IRQ ");console_put_u32(d->irq);}
                if(d->dma!=ISA_PNP_NONE){console_puts(" DMA ");console_put_u32(d->dma);}
                console_putc('\n');
            }
        }
    }
    if(g_system.ide_units){
        console_puts("IDE           PRESENT, UNIT MASK ");
        console_put_u32(g_system.ide_units); console_putc('\n');
    } else { console_puts("IDE           NOT PRESENT\n"); }
    if(g_system.acsi_devices){
        console_puts("ACSI          DEVICE MASK ");
        console_put_u32(g_system.acsi_devices); console_putc('\n');
    } else { console_puts("ACSI          NOT PRESENT\n"); }
    console_puts("STORAGE       USE F4 BOOT\n");
    console_puts("FLOPPY A      ");
    if(fdc_read_boot_sector(0u,fdc_sector)){
        console_puts("READ OK, SIG ");
        console_putc((char)fdc_sector[0]);console_putc((char)fdc_sector[1]);
        console_putc((char)fdc_sector[2]);console_putc((char)fdc_sector[3]);
        console_putc('\n');
    }else console_puts("NOT READY\n");
    console_puts("FAT12         ");
    if(fat12_probe()){
        console_puts("TEST.TXT OK, SIG ");
        console_putc((char)((fat12_dbg_sig>>24)&0xff));console_putc((char)((fat12_dbg_sig>>16)&0xff));
        console_putc((char)((fat12_dbg_sig>>8)&0xff));console_putc((char)(fat12_dbg_sig&0xff));
        console_putc('\n');
    }else console_puts("NOT MOUNTED\n");
    console_puts("\nESC/ENTER BACK");

    for (;;) {
        key=ikbd_scancode();
        if (key==0x01 || key==0x1c || key==0x72)
            return;
    }
}
