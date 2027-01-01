# ATOS 2.1 — an operating system for the Atari Mega ST with a 68030 / 68040 / 68060 accelerator

🇵🇱 [Polski](README.md) · 🇬🇧 English

**Version: 2.1-beta5 (2027-01-01)** · licence GPL-2.0-or-later · Aramis card hardware: CERN-OHL-S-2.0
([separate repository](https://github.com/vonnegut38/Aramis060))

ATOS is a custom system for the Atari Mega ST with a CPU accelerator card: a BIOS in ROM/Flash,
a multitasking kernel, a window compositor, a 256-colour desktop, a set of applications, a
"TOS world" (EmuTOS running in a window or full screen) for classic programs and – new in this
version – support for the **PCI bus** (Radeon/GeForce graphics cards) on the **Aramis 040/060** cards. Beta4 and beta5 added **networking and USB sticks through NetUSBee, a disk manager,
long file names and the WebATOS browser**.

![ATOS 2.1-beta3 desktop on Aramis 060 + Radeon 9000](docs/zrzuty/10_pulpit_060_radeon.png)

> **Status (2027-01-01):** the system runs in the Hatari emulator in every configuration listed
> below and has earlier been run on a real TF536. **The PCI version (Aramis 060) has been tested
> in the emulator only** – the Aramis boards have not been ordered yet.
> Networking and the browser have not been tried on real hardware yet. **HTTPS straight from the
> Atari on a 68030 is unreliable** (in the emulator the page sometimes loads and sometimes does not; it works on the 68060 and through the proxy).
> This is a **beta**: back up your data before you connect a disk that holds it.

---

## Contents
1. [Screenshots and pictures](#screenshots-and-pictures)
2. [Supported hardware](#supported-hardware)
3. [How it works](#how-it-works)
4. [Multitasking](#multitasking) – how it works and what is left to do
5. [Progress](#progress)
6. [Building](#building)
7. [Disk image and CF/SD card](#disk-image-and-cfsd-card)
8. [Files from a PC: USB stick and FAT32 cards](#files-from-a-pc-usb-stick-and-fat32-cards)
9. [Disk manager (DISKS)](#disk-manager-disks)
10. [Network: NetUSBee and drive N: (SMB)](#network-netusbee-and-drive-n-smb)
11. [Web browser (WebATOS)](#web-browser-webatos)
12. [Booting](#booting) – with the ATOS BIOS, from EmuTOS/TOS (with a reset), on the Aramis card
13. [Configuration](#configuration)
14. [Running in the Hatari emulator](#running-in-the-hatari-emulator)
15. [Repository layout and licences](#repository-layout-and-licences)

---

## Screenshots and pictures

### New in beta4 and beta5

| | |
|---|---|
| ![The 2.1-beta5 desktop (68030 + ET4000) with the Network, Disks and WWW icons](docs/zrzuty/16_pulpit_beta5.png)<br>The 2.1-beta5 desktop (68030 + ET4000) with the Network, Disks and WWW icons | ![WebATOS – start page (68030)](docs/zrzuty/17_webatos_start.png)<br>WebATOS – start page (68030) |
| ![WebATOS – tabs, CSS and tables](docs/zrzuty/18_webatos_css_tabele.png)<br>WebATOS – tabs, CSS and tables | ![WebATOS – GIF, PNG and JPEG images](docs/zrzuty/19_webatos_obrazki.png)<br>WebATOS – GIF, PNG and JPEG images |
| ![HTTPS straight from the Atari, emulated 68060 (content: Wikipedia, CC BY-SA 4.0)](docs/zrzuty/20_webatos_https_wikipedia.png)<br>HTTPS straight from the Atari, emulated 68060 (content: Wikipedia, CC BY-SA 4.0) | ![DISKS – the disk manager](docs/zrzuty/21_disks.png)<br>DISKS – the disk manager |
| ![NETWORK – TCP/IP settings](docs/zrzuty/22_network.png)<br>NETWORK – TCP/IP settings |![The onet.pl front page laid out by the proxy from RSS feeds (2027-01-01; text and pictures © Onet, shown to demonstrate the browser)](docs/zrzuty/23_webatos_portal.png)<br>The onet.pl front page laid out by the proxy from RSS feeds (2027-01-01; text and pictures © Onet, shown to demonstrate the browser) |
| ![The same page scrolled down: main story, headline list and cards](docs/zrzuty/24_webatos_portal_kafelki.png)<br>The same page scrolled down: main story, headline list and cards | |

### System and hardware

| | |
|---|---|
| ![Desktop on 68030 + ET4000](docs/zrzuty/01_pulpit_030_et4000.png)<br>Desktop, Mega ST + TF536 (68030) + ET4000, 800×600×256 | ![File windows](docs/zrzuty/02_okna_plikow.png)<br>Several file windows at once (My Atari, TOS) |
| ![Atari Commander](docs/zrzuty/03_atari_commander.png)<br>Atari Commander – two-panel file manager | ![Process manager](docs/zrzuty/04_menedzer_procesow.png)<br>Process manager (Task Manager) |
| ![Sysinfo 68030](docs/zrzuty/05_sysinfo_030.png)<br>Sysinfo on a 68030 with ET4000 (VOFA) | ![Settings](docs/zrzuty/06_settings.png)<br>Settings – screen modes |
| ![Modplay](docs/zrzuty/07_modplay.png)<br>Modplay – MOD/S3M/XM player | ![Plasma](docs/zrzuty/08_plasma.png)<br>Plasma demo in a window |
| ![Arkanoid](docs/zrzuty/09_arkanoid.png)<br>Arkanoid – a game in a window, 256 colours | ![Desktop on 68060 + Radeon](docs/zrzuty/10_pulpit_060_radeon.png)<br>Desktop on Aramis 060 + PCI Radeon 9000 |
| ![Sysinfo 68060 Radeon](docs/zrzuty/11_sysinfo_060_radeon9000.png)<br>Sysinfo: Motorola 68060, ATI Radeon 9000 RV250 | ![EmuTOS with PCI](docs/zrzuty/12_emutos_pci_aramis.png)<br>EmuTOS with PCI support on Aramis 060 (boot → ATOSBOOT → ATOS) |
| ![Task Manager with priorities (HIGH/NORM/LOW)](docs/zrzuty/13_taskmgr_priorytety.png)<br>Task Manager with priorities (HIGH/NORM/LOW) – PRIOTEST on a 68060 | ![Task Manager](docs/zrzuty/14_taskmgr_32_procesy.png)<br>Task Manager: 29 processes (12 rows + "+17 MORE"), 32 slots |
| ![Two TOS programs at once](docs/zrzuty/15_dwa_programy_tos.png)<br>Two TOS programs at once: the EmuTOS world and the TOS persona, each in its own window (68030) | |

The screenshots come from the Hatari emulator with a model of our hardware (test `tools/release_test.py`).

Renders of the Aramis 060 boards (Blender, from the KiCad files; details in the
[Aramis060](https://github.com/vonnegut38/Aramis060) repository):

| | |
|---|---|
| ![Aramis 060 – overview](docs/zrzuty/aramis_1_overview.jpg) | ![68060 on the board](docs/zrzuty/aramis_2_68060.jpg) |
| ![Ribbon cables](docs/zrzuty/aramis_3_tasmy.jpg) | ![CPU board, top view](docs/zrzuty/aramis_4_cpu_gora.jpg) |
| ![3× PCI board](docs/zrzuty/aramis_5_pci.jpg) | |

---

## Supported hardware

| Configuration | CPU | Memory | Graphics | Disk | Status |
|---|---|---|---|---|---|
| Mega ST + **TF536** | 68030 50 MHz (no FPU) | 4 MB ST + 64 MB ALT-RAM | ET4000 through the **VOFA** adapter (MegaBus), 800×600×256 | IDE / **CF** | works (Hatari, earlier tests on real hardware) |
| Mega ST + **PAK68/3 + FRAK/1** | 68030 | 4 MB ST + 16 MB TT-RAM | ET4000 / VOFA | **ACSI** (e.g. ACSI2STM, SD card) | works in Hatari |
| Mega ST + PAK68/3 **without FRAK** | 68030 | 4 MB ST only | Shifter mono 640×400 | ACSI | works, mono desktop, no ST mode |
| Mega ST + **Aramis 060** + 3× PCI board | 68060 50 MHz | 4 MB ST + 64 MB SDRAM | **PCI**: Radeon 7000/9000/9200, GeForce3 | IDE / CF | **emulator only** (board not produced yet) |
| Mega ST + Aramis 040 | 68040 / 68LC040 | as above | PCI / ET4000 | IDE / CF | emulator; the 040 design was superseded by the 060 |
| Mega ST **without an accelerator (68000)** | 68000 8 MHz | 4 MB ST | Shifter mono | ACSI | **closed** – last version: `KERNEL0.SYS` (see below) |

Notes:
- The kernel is built for the **68020 and later** (`-m68020-60 -msoft-float`): it runs on the 030,
  040 and 060, also without an FPU (the TF536 has none, nor do the 68LC040/LC060).
- **68000:** support was closed on 2026-12-04. On a 68000/68010 the BIOS loads the frozen kernel
  `\SYSTEM\KERNEL0.SYS` by itself (it is on the release image); new features are 030+ only.
- The full-screen **ST mode** (ST/STE games) needs a **68030** (it uses the 030 PMMU). On the
  040/060 TOS programs run in a window.
- Monitor: VGA on the ET4000/PCI card. If the card shows no picture, hold **Alt** at power-on –
  the picture goes back to the Shifter monitor.

---

## How it works

```
 power-on / reset
        │
        ▼
 ┌──────────────┐  or: TOS/EmuTOS in ROM → C:\AUTO\ATOSBOOT.PRG → ATOSBIOS.IMG into TT-RAM → reset
 │  ATOS BIOS   │  or: Aramis Flash loader → menu 1 ATOS BIOS / 2 EmuTOS / 3 TOS / R Recovery
 │  (ROM/Flash) │
 └──────┬───────┘  POST: CPU, memory, graphics (ET4000 / PCI PnP), clock, keyboard, disk, ISA PnP
        ▼
   \SYSTEM\BOOT.SYS ──► \SYSTEM\KERNEL.SYS  (68000: KERNEL0.SYS, fallback: KERNEL.BAK)
        ▼
   kernel: processes and messages, ST/TT memory, FAT12/16/32 with an AHDI or MBR table (reset-safe writes), drivers
   (\SYSTEM\DRV: ET4000, RADEON7K/9K, GF3, sound, USB with sticks, NET.SYS networking, drive N: through SMB.SYS), window compositor
        ▼
   INIT / GFX / GUI services ──► DESKTOP.APP (desktop, file windows, dock) + .APP applications
        ▼
   "TOS world": EmuTOS in RAM (WORLD.IMG / STTOS.IMG) – TOS/GEM programs in a window
   or full screen in ST mode (68030 only)
```

Main features:
- **Window compositor** in the kernel: every window has its own buffer, only changed areas are
  redrawn, and the upload to the card compares against a copy of the screen and writes only the
  words that changed (fast `movem.l` / `cmpm.l` loops).
- **Desktop**: several file windows at once, drag and drop (left button = copy, Alt = move,
  right button = "Copy here / Move here" menu), a dock, themes, an 8×16 UI font with lower case.
- **A/B kernel**: after 30 s of desktop uptime the kernel saves itself as `\SYSTEM\KERNEL.BAK`. If
  `KERNEL.SYS` is damaged, the BIOS takes the copy by itself; key **B** in the BIOS menu does the same.
- **Reset-safe file writes**: new content goes to free clusters and the directory entry switches
  over with a single sector write – after a power loss the file is complete (old or new).
- **PCI (Aramis)**: the BIOS detects the PLX 9054 bridge, does PCI Plug and Play and hands the
  result to the kernel; the kernel loads the card's driver from `\SYSTEM\DRV` (Radeon R100–RV280,
  GeForce3/4 Ti).
- **Built-in instrumentation**: the kernel keeps statistics (`atos_stats`) and a screen description
  (`atos_ui`) used by the automated tests (`tools/atosctl.py`, `tools/atos_perf.py`).

---

## Multitasking

### How it works today
ATOS has **preemptive multitasking** of native programs (`.APP`) on a single CPU. The code is in
`ATOS 2.1/system/kernel_exception.c` (processes, scheduler, system calls) and `kernel_entry.S`
(interrupts, context switching).

- **Clock:** the MFP Timer C interrupt (vector `$45`) is the only MFP interrupt source the kernel
  enables. Each of its ticks (50 per second) can interrupt a user program
  (`kernel_user_preempt_context`). The kernel then saves the process's registers D0–D7/A0–A6,
  USP, PC and SR, and the scheduler picks the next one.
- **Processes:** the table has **32 slots** when there are at least 4 MB of TT/ALT-RAM (the table
  itself lives in TT-RAM) and **12** on an ST without TT-RAM (`kernel_user_tables_init`); 4 of
  them are taken from boot by INIT, GFX, GUI and the desktop. Programs run in the CPU's **user mode** and ask the kernel
  for services with `trap #0` (frozen ABI 1.0, `include/app_abi.h`, `docs/APP-ABI.md`). Process
  states: READY, RUNNING, SLEEPING (`sleep`), WAITING (waiting for a child to end), INPUT (waiting
  for keyboard or mouse), MESSAGE (waiting for a message), SUSPENDED (paused in the process
  manager), TERMINATED.
- **Scheduler:** round robin with **time quanta** that depend on the **priority** (since ABI 1.6,
  call 97 `ATOS_CALL_PRIORITY`; in the Task Manager the PRIO button / F7):

  | Priority | session on screen | background session |
  |---|---|---|
  | HIGH | 32 ticks | 4 ticks |
  | NORMAL (default) | 16 ticks | 1 tick (one background process gets about 6% of the CPU) |
  | LOW | 4 ticks | 1 tick |

  A LOW process is also passed over every second turn while a NORMAL/HIGH process is waiting,
  but it is never starved. `sleep(0)` gives up the CPU voluntarily. After every tick control passes once through
  the kernel loop, which handles keyboard and mouse, wakes sleeping processes and composites a
  frame, so two programs that compute non-stop cannot starve the user interface.
- **Communication:** every process has a mailbox for 16 messages of four 32-bit words (keyboard and
  mouse events may take at most 4, the rest is kept for service replies). A process can
  register a **service** under a name (up to 16: INIT, GFX, GUI...) and clients send requests to
  it. The desktop and the applications draw into their own compositor windows through the GUI
  service. `spawn`/`wait` start child processes and wait for them.
- **Sessions:** 3 independent sessions (consoles or desktops), each with its own keyboard owner
  and focus; switch with **Shift+Alt+F10** or from the menu. Sessions work on the Shifter, on
  ET4000/VOFA and on PCI cards (Radeon/GeForce). A new session from the "Desk" list in the bar
  ("Add Desk") gets its own desktop.
- **Protection and limits:** every process has its own MMU address space (item 1 below), a memory quota (1 MB ST-RAM and up to 16 MB
  TT-RAM), stack and heap guards checked at every switch, an optional time watchdog and its own
  file handles. A fault in a process (bus error, address error, division by zero...) ends only
  that process; the process manager shows it as ZOMBIE.
- **The TOS world** (EmuTOS in a window) is **not** an `.APP` process: it runs as a separate time
  slice of the kernel loop, until the next Timer C tick. When the TOS window has no focus and its
  program is waiting for events, it gets every 8th slice; when it has the focus, it gets extra ones.

### What is left to do
1. ~~**Memory isolation (MMU)**~~ – **done 2026-12-29 (1a):** every `.APP` program has its own
   4 KB page tree (`system/kernel_mmu.c`) that holds only its image, stack and ALLOC blocks.
   Writing or reading someone else's memory (another process or the kernel) raises a bus error
   and ends only that program (-258). The kernel, interrupts, the TOS window and the TOS persona
   still see all memory: on the 68030 through TT0 for the supervisor function codes, on the
   68040/060 through DTT0/ITT0 for supervisor mode only. Translation is on only while an ATOS
   program runs, and the kernel sets the TT registers on every switch, because EmuTOS in the
   window changes them when it starts. Program images, stacks and ALLOC blocks are aligned to
   4 KB, so they do not share a page with kernel data. The MMU is enabled only after a probe (a
   `MOVES` read through a page remapped elsewhere): a CPU without an MMU, or Hatari with
   `--mmu off`, runs as before. Test `ATOS-MMU-TEST.command` (`tools/mmu_test.py`,
   `PRIOTEST MMU`): on 030 + ET4000 and 060 + Radeon (Hatari `--mmu on`) a child that tries to
   write and read its parent's block dies, the parent's marker stays, the system keeps running.
   **Left (1b):** read-only code pages, protecting programs started through the old RUN path
   (unaligned image), choosing the 040/060 cache mode on the real Aramis card.
2. **Several TOS programs at once** – **partly done 2026-12-29 (2a):** the TOS world (EmuTOS in a
   window) runs one program at a time. When it is busy, a second TOS program now goes to the
   **TOS persona** (`tos_prg.c`) and runs in its own window next to it – two TOS programs at
   once (before, the second one was refused). The persona runs on the 68000–68030; on the
   040/060 the second program still has to wait. Fixed in the persona on the way: relative paths
   are resolved against the current directory (start = the program's folder),
   Fcreate/Fdelete/Dcreate/Ddelete/Frename (they always reported an error) and writes that grow
   a file. Test `ATOS-TOS-MULTI-TEST.command` (`tools/tos_multi_test.py`, program `TOSCOUNT.TOS`
   in `\TOS\COUNT1` and `\TOS\COUNT2`): on the 030 two windows count at the same time for 20 s
   and both save their result.
   **Left (2b, plan G1.3–G1.5):** more than two programs – several persona instances (today about
   200 globals in `tos_prg.c`, `tos_vdi.c`, `tos_gdos.c`, `tos_audio.c` describe one program),
   each with its own window, keyboard and page 0; the persona on the 040/060.
3. **Non-preemptible kernel** – **partly done 2026-12-29 (3a):** a large file read (a READ call
   over 16 KB) no longer blocks the system. The process enters the `IO` state (shown in the Task
   Manager) and the kernel reads for it in 16 KB chunks between the time slices of other
   processes; after the last chunk the process returns with the result. Test
   `ATOS-IO-TEST.command` (`tools/io_test.py`, `PRIOTEST IO`/`IOB`) reads 1 MB while a second
   process measures its longest stall: on 060 + Radeon it drops from 574 ms to 53 ms, on
   030 + ET4000 from 5.9 s to 0.6 s. The cost: the read itself takes about 1.6 times longer.
   **Left (3b):** writes (SAVE), copying and directory operations are still synchronous; the
   IDE/ACSI drivers still use PIO without interrupts or a queue.
4. ~~**Table limits**~~ – **done 2026-12-29:** the process table is allocated at boot in TT/ALT-RAM
   (32 slots, 12 without TT-RAM), there are 16 services and the mailbox holds 16 messages; the
   Task Manager lists processes from all slots. Test `ATOS-TABLES-TEST.command`
   (`tools/tables_test.py`, `PRIOTEST MANY`): on 060 + Radeon and 030 + ET4000 it starts
   24 extra processes, 12 new services and 15 messages at once; the Task Manager then shows
   12 rows and "+17 MORE". Bug fixed on the way: with a full list the Task Manager sent more
   than 80 draw items in one batch, the kernel rejected it and the window never appeared.
5. ~~**Sessions on PCI cards**~~ – **checked 2026-12-29:** they already worked (the condition in
   `kernel_main.c` covers every card, Radeon included). The test `ATOS-SESSIONS-TEST.command`
   (`tools/sessions_pci_test.py`) on 060 + Radeon 9000 and 030 + ET4000 creates session 2
   ("Add Desk") and switches back and forth with Shift+Alt+F10.
6. ~~**Priorities**~~ – **done 2026-12-29:** HIGH / NORMAL / LOW (table above), ABI 1.6, PRIO
   column and button in the Task Manager. Test `ATOS-PRIO-TEST.command` (`tools/prio_test.py`,
   program `PRIOTEST.APP`): three processes counting for 5 s; on 060 + Radeon they reached
   HIGH 12,806, NORMAL 8,365, LOW 1,471, on 030 + ET4000 1,732 / 1,052 / 187.
7. **Tests on real hardware** – **prepared 2026-12-29:** the program `STRESS.APP` (in the image's
   `\SYSTEM\APP`, source `system/stress.c`) for a real Atari. From the terminal: `STRESS`
   (5 minutes), `STRESS 30` (30 minutes) or `STRESS T90` (90 seconds); a double-click works too.
   Every round:
   - 6 worker processes with random priorities allocate memory blocks in ST-RAM and TT-RAM, fill
     them with a pattern, keep checking it, free blocks and allocate new ones, and send a
     message to the main process every half second;
   - a file process reads `\SYSTEM\KERNEL.SYS` with one READ call (the checksum must be the same
     in every round), writes 32 KB to `C:\STRESS.DAT`, reads it back, compares and deletes it;
   - one process tries to write the main process's memory (with the MMU it dies).

   The main process collects the exit codes of all processes, counts errors and at the end
   compares the kernel's free memory with the starting value. Progress goes to the console, the
   report to `C:\STRESS.TXT`, written after every round, so it survives a hang. In Hatari
   (`ATOS-STRESS-TEST.command`, `tools/stress_test.py`, 90 s):

   | machine | rounds | processes | memory checked | MMU | result |
   |---|---|---|---|---|---|
   | 030 + ET4000 | 6 | 48 | 25 MB | intruder killed 6/6 | PASS |
   | 060 + Radeon (`--mmu off`) | 8 | 64 | 470 MB | no protection (no MMU) | PASS |

   The ~67 KB of TT-RAM missing on the 030 are MMU page trees the kernel keeps in process table
   slots for reuse. **Left:** run `STRESS 30` on the TF536 and on the Aramis 060 card and record
   the results here.

---

## Progress

**Done (works in Hatari, automated tests):**
- BIOS with POST, menu, disk check after an unclean shutdown, ISA PnP and PCI PnP
- boot from ROM, from `\AUTO` under TOS/EmuTOS (68030/040/060), from the Aramis Flash
- 020+ kernel, `KERNEL.BAK` copy and fallback to it, `KERNEL0.SYS` for the 68000
- 256-colour desktop, multiple windows, drag and drop, new look, fast window switching
- TOS world in a window (EmuTOS), ST mode for games (68030), `TOS.CFG` / `.SLV` files
- PCI drivers: Radeon 7000/9000/9200, GeForce3; ARABENCH (benchmark)
- the DISKS disk manager (AHDI and MBR, FAT16/FAT32 formatting), long file names (VFAT) in the kernel
- the WebATOS browser: tabs, HTML, CSS, tables, images; HTTPS through a proxy, and straight from the Atari on the 68060
- applications: Commander, Terminal, Sysinfo, Task Manager, Settings, Note, Modplay, Unpack/Unrar, Arkanoid
- NetUSBee: USB stick (FAT32/MBR) and networking – DHCP, DNS, TCP, drive **N:** from an SMB2 (Windows) share,
  sharing an Atari folder with Windows (SMB2 server), the NETWORK settings window

**In progress / to do:**
- WebATOS: HTTPS straight from the Atari on the 68030 (to be checked on a TF536), forms, cache
- testing networking, the USB stick and the browser on real hardware
- first run on a real **Aramis 060** card (boards not ordered yet)
- 68040/68060 MMU and format-7 exception frames (today the system boots with the MMU off)
- ST mode (full screen) on the 040/060 – today 030 only
- a crash screen (PANIC) readable on an 8 bpp card
- AES/VDI in a window are incomplete – some GEM programs work better in ST mode
- the remaining multitasking items listed [above](#what-is-left-to-do)

Details: `ATOS 2.1/CEL-SPRZETOWY.md` (030/040/PCI requirements), `ATOS 2.1/docs/BETA5-ZMIANY.TXT`
(both in Polish).

---

## Building

Requirements:
- **m68k-elf-gcc** (binutils + gcc for `m68k-elf`, with 68000 and 68020 multilibs), e.g. from
  Homebrew or built from source;
- **GNU make 4.x** (`gmake` on macOS – the system `make` 3.81 is not enough);
- **python3** (+ Pillow for the icons); the image tools need plain Python only.

```bash
cd "ATOS 2.1"
gmake TOS=1 -j8          # BIOS, kernel, applications, PCI drivers, ATOSBOOT.PRG + ATOSBIOS.IMG
gmake check              # host tests (FAT, compositor, graphics, video...)
```

Main outputs in `ATOS 2.1/build/`:

| File | What it is |
|---|---|
| `bios_mste.bin` | 256 KB ATOS BIOS at `$E00000` (TF536 EPROM / slot 1 of the Aramis Flash) |
| `bios_mste_hi.bin`, `_lo.bin` | the same BIOS split for two chips |
| `atos-bios-tf536-st-dual.bin` | dual ROM: ST BIOS + TF536 BIOS (2 banks) |
| `system/KERNEL.SYS` | kernel (68020+) |
| `system/ATOSBOOT.PRG`, `ATOSBIOS.IMG` | booting ATOS from TOS/EmuTOS (`C:\AUTO`) |
| `system/*.APP`, `*.SYS` | applications, services, drivers (`RADEON7K.SYS`, `RADEON9K.SYS`, `GF3.SYS`...) |

The EmuTOS used by the TOS world (`WORLD.IMG`, `STTOS.IMG`) is built from the EmuTOS sources with
the patches in `ATOS 2.1/port/` (upstream version in `port/UPSTREAM`, script `tools/vendor_emutos.sh`;
build scripts `tools/build_world.py` and `tools/build_sttos.py`).

---

## Disk image and CF/SD card

### Ready-made image
[Releases](https://github.com/vonnegut38/ATOS_SYSTEM_303/releases) has
`ATOS21_beta3_IDE_ACSI.img.zip` – a 768 MB image (C: 256 MB, D: 512 MB, AHDI/FAT16 partitions).
**The same image works for IDE/CF (TF536, Aramis) and ACSI (PAK68/3, ACSI2STM).** It contains
only ATOS, our programs and EmuTOS (GPL) – no Atari TOS and no commercial games.

Releases still holds **beta3** (no networking, DISKS or browser). Build the beta5 image yourself;
tester notes (in Polish): [BETA5-CZYTAJ.TXT](ATOS%202.1/docs/BETA5-CZYTAJ.TXT).

### Your own image
```bash
cd "ATOS 2.1"
gmake TOS=1 -j8
python3 tools/mk_release_image.py --source <previous-version-image.img> \
        --build build --out ATOS21.img --version 2.1-beta5 \
        --changes docs/BETA5-ZMIANY.TXT --readme docs/BETA5-CZYTAJ.TXT
python3 tools/fat_fsck.py ATOS21.img          # must report: 0 errors
```
`--source` is the image of the previous version (e.g. beta3 from Releases): the tool takes **only**
whitelisted files from it (system, our applications, icons), replaces the rest with fresh files
from `build/`, creates new partitions and checks the result. To copy a whole directory onto an
existing image use `tools/install_tree.py <image.img> <directory-in-image> <directory-on-disk>`;
after any change it is worth checking the image with `tools/fat_fsck.py`.

### Writing the card
The image is written **1:1 to the whole card** (not to a partition):
- macOS: `diskutil list` → `diskutil unmountDisk /dev/diskN` → `sudo dd if=ATOS21_beta3_IDE_ACSI.img of=/dev/rdiskN bs=4m`
- Linux: `sudo dd if=ATOS21_beta3_IDE_ACSI.img of=/dev/sdX bs=4M conv=fsync`
- Windows/macOS/Linux: **balenaEtcher**

The card must be **at least 1 GB**. For the **TF536 and Aramis** use a **CF card in IDE mode**
(CF→IDE 40/44-pin adapter); for **ACSI2STM** an SD card **up to 1 GB** (ACSI with 6-byte commands).
After writing you can check it on the computer: `python3 tools/fat_fsck.py /dev/rdiskN` (optional).

---

## Files from a PC: USB stick and FAT32 cards

Since 2026-12-29 ATOS reads and writes media prepared on a PC:
- **MBR partition table** (primary and extended partitions) next to the Atari table (AHDI),
  and media without a partition table; the AHDI table takes precedence;
- **FAT32** (next to FAT12/FAT16), writes included; the root directory as a cluster chain,
  28-bit FAT entries, the free cluster count from the FSInfo sector;
- **USB stick through NetUSBee** (`\SYSTEM\DRV\USB.SYS`, the ISP1160 on the ROM port):
  Bulk-Only USB mass storage with SCSI commands. When plugged in its partitions get the next
  drive letters (after C:, D:...), when removed they disappear, and when plugged in again
  they come back under the same letter.

How to move files from a PC:
1. Format the stick or card as **FAT32 with an MBR table**. Media larger than 32 GB usually
   come as exFAT, which ATOS does not read: reformat them as FAT32 (the Windows dialog only
   does this up to 32 GB; for larger ones use e.g. `fat32format` or `mkfs.vfat` on Linux).
2. Copy the files and plug the stick into the NetUSBee (or put the card into a CF/SD reader
   on IDE).
3. In ATOS the files appear under the next drive letter, e.g. `E:`.

**Long names (VFAT, since 30.12.2026)** – the kernel's FAT layer reads and writes long names
like Windows: a file opens under its long name or its 8.3 alias, in any part of a path; a new
file, a new folder, a rename and a move write the long-name entries and an alias
`NAME~1.EXT`, a delete and a move clear them – in the same transaction as the 8.3 entry (the
reset-safety stays).  A full directory grows by a cluster.  Characters: ASCII and the Latin
letters of the Atari character set (ä, é, ö, ü…) both ways, Polish letters read as plain
letters.  Today long names show over the network (the SMB server); file windows, Commander
and TOS programs still show 8.3 names (next step: new ABI calls for applications).

Limitations: exFAT and NTFS are not
supported; NetUSBee transfers are polled (no interrupts), so they are slower than IDE.

Tests: `ATOS-FAT32-TEST.command` (`tools/fat32_test.py`) builds an MBR + FAT32 image with
files also in clusters above 65535 and attaches it as a second IDE disk on the 030 and the 060;
the kernel reads files, writes a new file and folder, deletes a file, and the image is then
checked by an independent FAT32 reader and `fsck.fat` – PASS. `ATOS-USB-DISK-TEST.command`
(`tools/usb_disk_test.py`) does the same through a USB stick on the NetUSBee in Hatari (the
emulator got a mass storage device: `--netusbee on --usb-disk <image>`) – PASS. It has not
been tested on a real NetUSBee yet.

## Disk manager (DISKS)

Since 30.12.2026 ATOS has a graphical disk manager in the spirit of Windows Disk
Management and the Amiga HDToolBox: the **Disks** icon on the desktop
(`\SYSTEM\APP\DISKS.APP`).
- Left: the disks - IDE master/slave, ACSI 0-7, a USB stick on NetUSBee, floppy A:.
  The ROM reports the boot disk's size and USB reports its own; other disks are measured
  by reading ("PROBED").
- Right: the selected disk - table type, a bar with the partitions (click to select)
  and the list: drive letter, size, file system, label.
- Buttons (and keys F1-F7): **NEW AHDI** - an Atari table (TOS/EmuTOS, FAT16, up to 4
  partitions of max. 512 MB), **NEW MBR** - a PC table (USB stick, a card for a PC:
  FAT32 from 512 MB, smaller ones FAT16), **ADD** - a partition of SIZE MB (empty = all
  free space), **DELETE**, **FORMAT** - the selected partition (or a 720 KB floppy in A:),
  **WRITE** - writes the table and formats the new partitions, **UNDO**. Label from LABEL.
- Changes stay in the window until written; every write must be confirmed by typing `YES`.
- **The boot disk is read only.** The disk's volumes go offline before a write and the
  table is read again after it: new partitions get drive letters without a restart -
  the letters the disk had before (D: stays D:).

Kernel: a new call `ATOS_CALL_DISK` (99, `include/atos_disk.h`) - disk list, sector read
and write (ST-RAM bounce buffer; refused for the boot disk and for a disk whose volumes
are attached), detach and rescan. Tables and formatting: `system/diskcore.c` (the same
code is checked on the PC: `tests/test_diskcore_host.c` + `fsck.fat`). Hatari test:
`ATOS-DISKS-TEST.command` (`tools/disks_test.py`) - a blank 1 GB IDE slave, AHDI
300 + 512 MB, then MBR FAT32, `fsck.fat` on the image.

## Network: NetUSBee and drive N: (SMB)

Since 29.12.2026 ATOS has networking through the **NetUSBee** (its Ethernet half: the RTL8019AS on the ROM port).
- `\SYSTEM\DRV\NET.SYS` – RTL8019 driver (polled, the ROM port has no interrupt line) and an
  IPv4 stack: ARP, ICMP (ping), UDP, a **DHCP** client, a **DNS** resolver and a small **TCP**
  (outgoing connections, retransmission). It loads by itself when the kernel finds a NetUSBee.
- `\SYSTEM\DRV\SMB.SYS` – an **SMB2** client (dialects 2.0.2 and 2.1): NTLMv2 logon in SPNEGO,
  every request signed with HMAC-SHA256, the server's reply signatures checked. A Windows
  (or Samba, macOS, NAS) share becomes **drive N:** in ATOS and works wherever other drives do:
  the file window, Commander, TOS programs (open, read, write, new folder, rename/move,
  delete). Long names show up as 8.3 (the server's short name, or `NAME~1.EXT` made by ATOS).

**The NETWORK window** (`\SYSTEM\APP\NETWORK.APP`, the *Network* icon on the desktop) – like
"Internet Protocol Version 4 (TCP/IPv4)" in Windows:
- page **TCP/IP**: the current state (address, mask, gateway, DNS, MAC, frames received, DHCP
  state), **DHCP** or a **static address** (IP, subnet mask, gateway), the **DNS** server (empty
  with DHCP = from the DHCP server) and the **host name** (sent to the DHCP server);
- page **SHARE N:**: server, share, user, password (shown as stars), domain, port;
- **APPLY** checks the entries (bad address, mask, a gateway outside the subnet), writes
  `\SYSTEM\NET.CFG` and `\SYSTEM\SMB.CFG` and applies them at once – **no restart**.
Keys: TAB / arrows – next field, F1 / F2 – page, ENTER – APPLY, ESC – close.

`\SYSTEM\NET.CFG` (no file = DHCP):
```
DHCP=0
IP=192.168.1.50
MASK=255.255.255.0
GW=192.168.1.1
DNS=192.168.1.1
HOSTNAME=MEGAST
```

Share configuration – the file `\SYSTEM\SMB.CFG` (without it SMB.SYS does not load and there is no N:):
```
SERVER=192.168.1.10
SHARE=atari
USER=jan
PASSWORD=secret
DOMAIN=
PORT=445
```
`SERVER` is an IP address or a name (resolved through the DNS server from DHCP). An empty
`DOMAIN` means the domain the server announces (a local account). On Windows: share a folder
and give the user write access. The password is stored in plain text – use an account made
only for this share.

Limits: no SMB 3 encryption (a share that requires encryption will not work), no SMB1, 8.3
names only, operations block (the kernel waits for the server as it does for a disk), speed is
bounded by the polled ROM port. FTP and a file server (ATOS as a share) – not yet.

Tests: `ATOS-NET-ALL.command` builds the Aramis Hatari with the RTL8019 emulation (libslirp:
network 10.0.2.x, the Mac = 10.0.2.2) and runs `tools/net_test.py` (DHCP, ping, DNS, a 20000-byte
TCP echo – PASS), `tools/netcfg_test.py` (a static address from NET.CFG, traffic on it, the
NETWORK window, switching to DHCP without a restart – PASS) and `tools/smb_test.py` (an impacket SMB server on the Mac: write, stat, read,
a listing with a long name, 100000 bytes, writing inside a file, mkdir, move, delete – PASS).
`tests/test_smb_client.py` checks SMB.SYS on the host (Linux + impacket), including detection
of a bad signature. Not yet tested on a real NetUSBee or against a real Windows server.

### Sharing: an Atari folder as a drive in Windows

ATOS can also be a **file server** for Windows: a chosen folder of drive C: shows up in Windows
as a network drive ("Map network drive", e.g. `\\MEGAST\ATARI` or `\\192.168.1.50\ATARI`).
- `\SYSTEM\DRV\SMBD.SYS` – an **SMB2** server (2.0.2 / 2.1 – spoken by Windows 7, 10 and 11):
  **NTLMv2** logon with the password checked on the Atari (no guest access), session key
  exchange, HMAC-SHA256 signed replies and checked request signatures; up to 2 clients.
- NET.SYS accepts incoming connections (port 445) and answers NetBIOS queries for the computer
  name (`HOSTNAME`), so Windows finds the Atari by name, not only by IP.
- In the NETWORK window, page **SHARING**: `[X] SHARE FOLDER`, share name, folder (on C:),
  user, password, `[X] READ ONLY`. APPLY starts the server at once. File:
  `\SYSTEM\SMBD.CFG` (`ENABLE=1`, `NAME=ATARI`, `PATH=C:\`, `READONLY=0`, `USER=`, `PASSWORD=`).

In Windows: Explorer → This PC → Map network drive → `\\MEGAST\ATARI`, tick "Connect using
different credentials" and give the user and password from the SHARING page.

Long names work (VFAT in the kernel): Windows sees and creates files with long names.
Limits: drive C: only; a file written from Windows is kept in memory and
written to the Atari disk when it is closed (up to 32 MB per file); no change notifications
(refresh Explorer with F5); speed is bounded by the NetUSBee (tens of KB/s).

Tests: `ATOS-SMBD-TEST.command` (`tools/smbd_test.py`) – in Hatari slirp forwards the Mac's port
44500 to the Atari's 445; an impacket client (SMB2 + NTLMv2 + SPNEGO, like Windows) logs on,
reads, writes, makes a folder, moves, deletes, uses long names; a wrong password is refused;
the image is checked with fsck afterwards.  The server is also tested on the host
(`tests/smbd_host.c`) with impacket and smbprotocol clients – the latter requires signing and
uses compound requests.

## Web browser (WebATOS)

Since 31.12.2026 (stage A) ATOS has its own browser: the **WWW** icon on the desktop
(`\SYSTEM\APP\WEB.APP`). A small engine of its own, written for the Atari (no JavaScript, Flash, Java).
- **Tabs like Opera**: Ctrl+T new, Ctrl+W close, Ctrl+Tab next, click "+"; the right
  button on a link opens it in a new tab; an orange dot = the tab is loading.
- Toolbar: back, forward, reload/stop, home, address (Ctrl+L / F6). Words without a dot in
  the address bar = a FrogFind search.
- **CSS (stage B, 31.12.2026)**: `<style>`, `style=""` and `<link rel=stylesheet>` files (fetched after the page, then the page is laid out again): tag/class/id selectors, descendant and child, `@media` (window width), `!important`; `display` (including `none` - hidden menus and banners disappear), colours and backgrounds, bold, italic, font size, `text-align`, `text-decoration`, `list-style:none`, indents, "sr-only" hidden text. `CSS=0` in WEB.CFG turns stylesheet downloads off.
- **Tables**: column widths from the content (as browsers do: longest word and the whole text), `width`, `colspan`, `border`, `cellpadding`, cell and row backgrounds, nested tables.
- **Images (stage C, 31.12.2026)**: the browser's own GIF, PNG and JPEG (baseline) decoders; each image is scaled to its place on the page while it is decoded and dithered to the system palette (no full-size copy in memory). On the **68040/68060 images are on**, on the **68030 off**: boxes with the description instead, a click (or the right button on an image link) loads one image, the **IMG** button or Ctrl+I all of them. `IMAGES=on|off` in WEB.CFG changes the default. The page shows at once, images follow one by one (the tab on screen first). Through the proxy with Pillow (`pip3 install pillow`) WebP, AVIF, progressive JPEG and interlaced PNG become plain PNG, and on the 030 every image is cut down to 640 pixels and 128 colours.
- **HTTPS straight from the Atari (stage D, 31.12.2026)**: TLS 1.0-1.2 with [BearSSL](https://bearssl.org/) (MIT licence, `third_party/bearssl`), no proxy needed. Server certificates are checked against `\SYSTEM\WEB\CACERTS.BIN` (root authorities, made at build time by `tools/mk_web_cacerts.py` from the macOS system certificate store) and the Atari's clock (new call `ATOS_CALL_DATETIME`); without a clock the date comes from the first server's `Date` header. ChaCha20 suites first (cheaper than AES on a 68030). The certificate chain is checked right after the handshake, before any data is shown; later connections resume the session.
- **HTTPS status (2027-01-01, Hatari):** on the 68060 example.com and Wikipedia load. **On the 68030 example.com is unreliable** - it loaded in one run, and in the next the server closed the connection before answering (the 030 emulation runs slower than real time, so a real TF536 still has to be tried). Until then use the proxy on the 030. TLS 1.3-only sites still need the proxy. `HTTPS=auto|direct|proxy` in WEB.CFG: `auto` = through the proxy when one is set (faster on the 030), otherwise direct.
- Engine: tolerant HTML parser (as browsers are: missing end tags, entities, `<head>`
  without `</head>`), headings, bold, italic, code, lists, quotes, `pre`, rules, alignment,
  links, forms as boxes. Polish and other Latin
  letters (UTF-8, ISO-8859-2, Windows-1250), own proportional fonts (DejaVu).
- HTTP/1.1 (chunked, redirects, error pages) through new kernel calls for applications:
  `ATOS_CALL_NET` 2-7 (DNS and TCP, `include/atos_net.h`).
- **Proxy** on a PC/Mac - `tools/atos_web_proxy.py` (plain Python,
  no extra packages) fetches the page over HTTPS and gives the Atari plain HTTP in UTF-8;
  `\SYSTEM\WEB.CFG` line `PROXY=pc-address:8080`.
- **Simplified mode** in the proxy (`tools/atos_web_simplify.py`): big pages (portals) reach the
  Atari as one column without scripts, adverts or cookie boxes, menus moved to the end; in a
  test 380-480 KB shrank to 14-75 KB. The "Oryginal" link on top gives the unchanged page,
  `--full` turns simplifying off, `--simple` forces it. No JavaScript is run (the onet.pl front page is
  laid out by the proxy from RSS feeds: header, section bar, main story with a picture and cards;
  pictures are scaled with Pillow, or on a Mac without it with the system `sips`); sites that refuse programs (allegro.pl,
  eBay search) still do not work.
- `\SYSTEM\WEB.CFG`: `HOME=` start page, `START=url|url` tabs opened at start,
  `PROXY=host:port`, `CSS=0`, `IMAGES=on|off`, `HTTPS=auto|direct|proxy`.
- Needs an 8 bpp graphics card mode (ET4000, PCI).

Fixed after the beta5 image: the browser could lose the end of a download when the server closed
the connection right away (pictures went missing, for example). The fix is in the sources.

Plan: E - forms, cache, parts in assembler.
Hatari test: `ATOS-WEB-TEST.command` (`tools/web_test.py`) - a test page and a 404 over
HTTP, https://example.com through the proxy, and HTTPS straight from the Atari (68060 and 68030).

## Booting

### A. ATOS BIOS in ROM / EPROM (TF536)
Burn `bios_mste.bin` into the EPROM (`$E00000`, 256 KB; two chips: `_hi` / `_lo`) and switch the
computer on. The BIOS shows the POST list and after 2 s boots ATOS from drive C:.
- any key during the countdown = BIOS menu (F1 setup, F3 hardware list, ...);
- **B** in the menu = boot the previous kernel (`KERNEL.BAK`);
- **Alt** at power-on = picture on the Shifter monitor (if the card shows no picture).

### B. From TOS or EmuTOS in ROM (no EPROM swap) – "with a reset"
1. Switch on the computer with TOS/EmuTOS. TOS runs `C:\AUTO\ATOSBOOT.PRG`
   (original TOS needs a hard-disk driver – otherwise use a boot floppy).
2. `ATOSBOOT` loads `C:\AUTO\ATOSBIOS.IMG` (the ATOS BIOS linked for TT-RAM at `$01000000`),
   copies it into TT/ALT-RAM, turns off the caches, the MMU and interrupts, **resets** and jumps to
   the BIOS. Works on the 68030 (PMMU) and the 68040/68060 (MOVEC TC/TT).
3. From then on the computer boots as if the ATOS BIOS were in ROM.
- **Alternate held at boot** = stay in TOS/EmuTOS.
- Back to TOS: **Desk > Shut down** or **Restart** in ATOS, then power-cycle the computer or reset
  with Alternate held (the BIOS in TT-RAM does not survive a power-off).
- EmuTOS in ROM sees the IDE/ACSI disk by itself; to boot from a floppy press **A** on the EmuTOS screen.

### C. Aramis 060 card (Flash with a loader)
At power-on the loader shows a menu: **1** ATOS BIOS, **2** EmuTOS (with PCI), **3** TOS 2.06,
**R** Recovery (protected EmuTOS). After 2 s the **last chosen** system starts; keys 1/2/3 change
the default. Jumper J11 2–3 = Recovery. The choice also applies after a reset/restart.
- **EmuTOS → ATOS**: choose **2**; EmuTOS with PCI shows the bridge and the graphics card, runs
  `C:\AUTO\ATOSBOOT.PRG` and continues as in B.
- The TOS 2.06 image is Atari's property and is not published – you write slot 3 yourself
  (`mkflash.py --tos` or `ARAMFLSH.PRG` from the Atari).
Details on the Flash, JTAG and CPLD programming: the [Aramis060](https://github.com/vonnegut38/Aramis060) repository.

### Shutting down and restarting ATOS
- **Desk > Shut down...** – safe shutdown ("IT IS NOW SAFE TO SWITCH OFF");
- **Desk > Restart...** or **Ctrl+Alt+Del** – restart;
- after a reset or power loss the BIOS runs a **DISK CHECK** of drive C: in the START line.

---

## Configuration

| Where | What it sets |
|---|---|
| BIOS menu (a key during the countdown) | boot disk, boot delay, video driver, blitter, language |
| `C:\BIOS.CFG` | saved BIOS settings (CRC; damaged = defaults) |
| `\SYSTEM\DESKTOP.CFG` | resolution (`RES=`), theme, wallpaper, icon positions |
| `\SYSTEM\LOOK.CFG` | look, `FONT=0` = classic font |
| `\SYSTEM\DOCK.CFG`, `LAUNCH.CFG`, `MENU.CFG` | dock, desktop icons, menu |
| `\SYSTEM\DRV\` | drivers loaded when the hardware is present (ET4000, RADEON*, GF3, sound, USB) |
| `TOS.CFG` in a TOS program's folder | `FULLSCREEN=1`, `MACHINE=STE`, `WRITE=1`, `TTRAM=1` |
| `PROGRAM.SLV` next to the program | `MODE=ST/STE/WINDOW`, code patches (in the style of WHDLoad) |

Save `.CFG` files edited on a PC with **LF** line endings. Options inside the system:
**Options > Settings / Themes / TOS settings / Set preferences**.

---

## Running in the Hatari emulator

The repository has macOS scripts (double-click in Finder) built on a Hatari with a model of our
hardware (TF536, VOFA/ET4000; for Aramis – the card and PCI model from the
`software/hatari-aramis-pci.patch` patch in the Aramis060 repository):

| Script (`ATOS 2.1/`) | What it does |
|---|---|
| `ATOS-DEV.command` | builds the system, makes a copy of the image and starts Hatari (TF536 + ET4000) |
| `ATOS-040.command` | the same with a 68040 |
| `ATOS-PERF.command` | performance test with time limits (`work/PERF.TXT`) |
| `ATOS-AB-TEST.command` | A/B kernel test and fallback to `KERNEL.BAK` |
| `ATOS-040-TEST.command` | boot test on the 68040 |
| `ATOS-RELEASE-TEST.command` | release image test on three machines + screenshots |

By hand (TF536 + ET4000):
```bash
hatari --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --tf536 on --ttram 64 \
       --graphics-card vofa --gfx-chip et4000 --monitor rgb --mmu on \
       --patch-tos false --tos "ATOS 2.1/build/bios_mste.bin" --ide-master ATOS21_beta3_IDE_ACSI.img
```
Aramis 060 + PCI Radeon 9000 (Hatari with the patches from the Aramis060 repository):
```bash
hatari --machine megast --cpulevel 6 --fpu internal --cpuclock 32 --memsize 4 --ttram 64 \
       --tf536 on --mmu off --graphics-card none --aramis-pci on --aramis-pci-card r9k \
       --monitor rgb --patch-tos false --tos "ATOS 2.1/build/bios_mste.bin" \
       --ide-master ATOS21_beta3_IDE_ACSI.img
```
`--aramis-pci-card`: `r9k` (Radeon 9000), `r7k` (Radeon 7000), `gf3` (GeForce3), `vga`, `none`.
Instead of the BIOS you can pass EmuTOS with PCI (`EMUTOS-ARAMIS-PCI.img`) – then the boot goes
through `C:\AUTO\ATOSBOOT.PRG`. Hatari accepts `--cpuclock` 8/16/32 MHz only.

---

## Repository layout and licences

| Path | Contents |
|---|---|
| `ATOS 2.1/` | **current sources**: BIOS (`boot/`, `hw/`, `loader/`, `ui/`, `main.c`), kernel and applications (`system/`), headers, linker scripts, tests, tools, documentation (`docs/`) |
| `ATOS 2.1/port/` | EmuTOS (upstream + ATOS patches) for the TOS world |
| `docs/zrzuty/` | screenshots and renders used in this README |
| `display-demo/`, `commander*/`, `atari-030-port/`, `files-pasted-by-the-user-projekt/` | archive of earlier stages |

Most of the in-tree documentation and comments are in Polish; the code identifiers are in English.

- ATOS: **GPL-2.0-or-later**; EmuTOS: GPL-2.0; dmc_unrar: GPL; micromod: licence in `LICENSES/`.
- Aramis hardware: boards **CERN-OHL-S-2.0**, CPLD/loader/software GPL-2.0-or-later, documentation
  and renders CC BY-SA 4.0 (including the copies `docs/zrzuty/aramis_*.jpg`) – details in
  `LICENSE.md` of the Aramis060 repository.
- The repository and the images contain **no** Atari TOS and no commercial games or programs.
