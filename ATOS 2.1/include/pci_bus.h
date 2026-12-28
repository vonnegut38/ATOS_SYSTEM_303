#ifndef ATOS_PCI_BUS_H
#define ATOS_PCI_BUS_H
#include <stdint.h>
#include "pci_pnp.h"
/* hw/pci_bus.c: PCI option of the Aramis v5 card (PLX 9054). */
enum { PCI_STATE_NOT_RUN, PCI_STATE_NO_BUS, PCI_STATE_EMPTY, PCI_STATE_DEVICES };
extern pci_pnp_result_t g_pci_pnp;
extern uint8_t g_pci_state;
void pci_bus_detect(void);
#endif
