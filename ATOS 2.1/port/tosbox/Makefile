# EmuTOS VDI as an ATOS component ("TOS in a window", stage 1).
#
# The point of this target is the SEAM, not a program: it compiles EmuTOS's VDI
# and the two data objects it needs (Line-A variables, built-in fonts) and links
# them against the ATOS shim.  A clean link with zero undefined symbols means the
# drawing engine is fully ported: everything above it (AES, GEMDOS) is EmuTOS and
# everything below it (screen, palette, input, disk) is ATOS.
#
#   make            -> build/vdi.o (relocatable) + build/vdi.elf (link check)
#   make EMUTOS=... -> use another EmuTOS source tree
#
# EmuTOS is built with its own ABI flags: -mshort, leading underscores and the
# optional register prefix (its inline asm writes %d0 without the '%').
EMUTOS ?= ../../work/emutos-build
OBJ    ?= build
CC     := m68k-elf-gcc

AESFLAGS := -m68000 -mshort -Os -ffreestanding -fleading-underscore \
            -Wa,--register-prefix-optional -fno-reorder-functions \
            --param=min-pagesize=0 -DELF_TOOLCHAIN \
            -I$(EMUTOS)/include -I$(EMUTOS) -I$(EMUTOS)/vdi

VDI_C := vdi_bezier vdi_col vdi_control vdi_esc vdi_fill vdi_gdp vdi_input \
         vdi_line vdi_main vdi_marker vdi_misc vdi_mouse vdi_raster vdi_text \
         vdi_textblit
VDI_S := endvdi vdi_asm vdi_blit vdi_tblit

OBJS := $(addprefix $(OBJ)/vdi/,$(addsuffix .o,$(VDI_C) $(VDI_S))) \
        $(OBJ)/vdi/lineavars.o $(OBJ)/vdi/font.o \
        $(OBJ)/glue/atos_vdi_glue.o $(OBJ)/glue/atos_math.o

.PHONY: all clean
all: $(OBJ)/vdi.o $(OBJ)/vdi.elf
	@echo "SEAM OK: EmuTOS VDI linked against ATOS (0 undefined)"

$(OBJ)/vdi/%.o: $(EMUTOS)/vdi/%.c
	@mkdir -p $(@D)
	$(CC) $(AESFLAGS) -c $< -o $@

$(OBJ)/vdi/%.o: $(EMUTOS)/vdi/%.S
	@mkdir -p $(@D)
	$(CC) $(AESFLAGS) -c $< -o $@

$(OBJ)/vdi/lineavars.o: $(EMUTOS)/bios/lineavars.S
	@mkdir -p $(@D)
	$(CC) $(AESFLAGS) -c $< -o $@

$(OBJ)/vdi/font.o: $(EMUTOS)/bios/font.c
	@mkdir -p $(@D)
	$(CC) $(AESFLAGS) -c $< -o $@

$(OBJ)/glue/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(AESFLAGS) -c $< -o $@

$(OBJ)/vdi.o: $(OBJS)
	m68k-elf-ld -r -o $@ $(OBJS)

# Link check: the same objects plus a dummy entry point must resolve everything.
$(OBJ)/vdi.elf: $(OBJ)/vdi.o $(OBJ)/start.o
	$(CC) -m68000 -nostdlib -nostartfiles -Wl,-Ttext=0x1000 -o $@ $^

$(OBJ)/start.o: start.S
	@mkdir -p $(@D)
	$(CC) -m68000 -c $< -o $@

clean:
	rm -rf $(OBJ)
