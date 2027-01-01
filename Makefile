# =============================================================================
# GemOS Makefile
# =============================================================================
# Prerequisites:
#   - nasm
#   - an i686-elf or x86_64-elf cross toolchain, or a host gcc/binutils that
#     accept -m32 / -m elf_i386 (fallback, used by CI)
#   - qemu-system-i386 (run, debug, tools/smoke.sh)
#   - rustc with the i586-unknown-linux-gnu target (the hosted File Explorer)
#
# Targets:
#   make all    - build build/gemos.img (system disk: boot area + GemFS),
#                 build/update.img (FAT12 floppy with the system package),
#                 build/install.img (the install floppy) and build/gemos.iso
#                 (the install CD: that floppy and the system package)
#   make run-setup - install GemOS from the install floppy onto an empty
#                 disk in QEMU (build/setup-disk.img), then start it
#   make run-cd - the same from the install CD
#   make run    - boot build/disk.img in QEMU: a copy of the system disk
#                 that keeps its files; each run puts the new boot loader
#                 and kernel in front of them. FLOPPY=image puts a floppy in
#                 drive A (QEMU monitor: change floppy0 image)
#   make rust    - build the Rust demo and its disk
#   make run-rust / test-rust - run the Rust demo / test it across QEMU CPUs
#   make debug  - same as run, paused, with a GDB stub on :1234
#   make selftest - build build/selftest/gemos.img, the kernel self-test
#                 (kernel/selftest.c; run it with tools/smoke.sh --selftest)
#   make check-cpu - the kernel and programs run on Pentium-class CPUs
#   make clean  - remove build/
#   make info   - show the toolchain and the object list
#
# Smoke test: tools/smoke.sh
# =============================================================================

# Toolchain: prefer an i686-elf cross compiler, then x86_64-elf with -m32,
# then the host toolchain with -m32.
ifneq ($(shell which i686-elf-gcc 2>/dev/null),)
    CC := i686-elf-gcc
    LD := i686-elf-ld
    OBJCOPY := i686-elf-objcopy
    CROSS_COMPILE := 1
else ifneq ($(shell which x86_64-elf-gcc 2>/dev/null),)
    CC := x86_64-elf-gcc
    LD := x86_64-elf-ld
    OBJCOPY := x86_64-elf-objcopy
    CROSS_COMPILE := 1
else
    $(warning No x86 cross-compiler found. Please install i686-elf-gcc or x86_64-elf-gcc)
    CC := gcc
    LD := ld
    OBJCOPY := objcopy
    CROSS_COMPILE := 0
endif

AS := nasm
QEMU := $(shell which qemu-system-i386 2>/dev/null || echo /opt/homebrew/bin/qemu-system-i386)
RUSTC ?= rustc

# Directories
BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
BOOT_DIR := boot
USERLAND_DIR := userland

# Compiler flags
CFLAGS := -m32 -ffreestanding -fno-pie -fno-stack-protector
CFLAGS += -nostdlib -nostdinc -fno-builtin
# No unwinder in the kernel or userland: do not emit .eh_frame
CFLAGS += -fno-asynchronous-unwind-tables
CFLAGS += -Wall -Wextra -Werror
CFLAGS += -O2 -g
CFLAGS += -I. -Iinclude
CFLAGS += -mno-sse -mno-sse2 -mno-mmx
# Pentium-class code: K6, K6-2 and Pentium MMX have no CMOV or long NOPs
CFLAGS += -march=i586
USERLAND_CFLAGS := $(filter-out -g -O2,$(CFLAGS)) -Os

# GemOS version: in the kernel header (kernel/entry.S) and the system package
GEMOS_VERSION := $(shell cat VERSION)
DEPFLAGS := -MMD -MP

# Linker flags
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib
USER_LDSCRIPT := $(USERLAND_DIR)/user_linker.ld
RUST_DIR := $(USERLAND_DIR)/rust
RUST_BUILD_DIR := $(BUILD_DIR)/rust
# This target supplies core for baseline x86 without SSE2. GemOS links the
# resulting code with its own startup, system calls and memory routines.
GEMOS_RUSTFLAGS := --target i586-unknown-linux-gnu --edition 2024 \
                   -C panic=abort -C relocation-model=static \
                   -C opt-level=s -C codegen-units=1

# Output files
BOOT_STAGE1 := $(BUILD_DIR)/boot.bin
BOOT_STAGE2 := $(BUILD_DIR)/loader.bin
KERNEL_ELF := $(BUILD_DIR)/kernel.elf
KERNEL_BIN := $(BUILD_DIR)/kernel.bin
OS_IMAGE := $(BUILD_DIR)/gemos.img
DISK_IMAGE := $(BUILD_DIR)/disk.img
UPDATE_IMAGE := $(BUILD_DIR)/update.img
INSTALL_IMAGE := $(BUILD_DIR)/install.img
SYSTEM_PACKAGE := $(BUILD_DIR)/GEMOS.GPK
RICHTEXT_PACKAGE := $(BUILD_DIR)/RICHTEXT.GPK
RICHTEXT_FONTS := $(wildcard assets/richtext/*.GFN) assets/richtext/OFL-FONTS.TXT
CD_IMAGE := $(BUILD_DIR)/gemos.iso
CD_BOOTSTRAP := $(BUILD_DIR)/cdboot.bin
CD_STAGE2 := $(BUILD_DIR)/cdloader.bin
CD_BOOT_IMAGE := $(BUILD_DIR)/bootcd.bin
CD_INSTALL_AREA := $(BUILD_DIR)/install-cd.img
RUST_SDK := $(RUST_BUILD_DIR)/libgemos.rlib
RUST_DEMO_LIB := $(RUST_BUILD_DIR)/librustdemo.a
RUST_EXPLORER_LIB := $(RUST_BUILD_DIR)/libexplorer.a
RUST_VERSIONS_LIB := $(RUST_BUILD_DIR)/libversions.a
RUST_SETUP_LIB := $(RUST_BUILD_DIR)/libsetup.a
RUST_DEMO := $(RUST_BUILD_DIR)/rustdemo.elf
RUST_DATA_IMAGE := $(RUST_BUILD_DIR)/data.img

# =============================================================================
# Sources
# =============================================================================
# The order below is the link order. entry.S must stay first: stage 2 jumps
# to the first byte of the kernel image (0x100000), which must be _start.
KERNEL_ASM_SOURCES := kernel/entry.S kernel/interrupts.S \
                      kernel/context_switch.S kernel/gdt_flush.S drivers/apm.S

KERNEL_C_SOURCES := kernel/kernel.c kernel/boot_log.c kernel/console.c kernel/gdt.c kernel/idt.c \
                    kernel/fpu.c \
                    kernel/isr.c kernel/scheduler.c kernel/process.c kernel/elf.c \
                    kernel/syscall.c kernel/heap.c \
                    kernel/event.c kernel/memory/paging.c kernel/memory/pmm.c \
                    kernel/memory/kstack.c kernel/memory/pool.c \
                    kernel/gfx/rect.c kernel/gfx/context.c kernel/gfx/primitives.c \
                    kernel/gfx/icons.c \
                    kernel/gfx/font/font.c \
                    kernel/gui/desktop.c kernel/gui/default_wallpaper.c kernel/gui/wallpaper.c kernel/gui/user_draw.c kernel/gui/sheet.c kernel/gui/window/window.c \
                    kernel/gui/wm/wm.c kernel/gui/topbar/topbar.c kernel/ui/round.c \
                    kernel/ui/ui_scale.c kernel/ui/menu.c kernel/ui/dock/dock.c \
                    kernel/ui/cursor.c kernel/ui/focus.c kernel/ui/textcon.c \
                    kernel/app/app_manager.c kernel/fs/disk_work.c kernel/fs/copy_job.c apps/testapp/testapp.c \
                    apps/about/uabout_launcher.c apps/system/zones.c apps/system/task_manager.c apps/system/settings.c \
                    apps/terminal/terminal.c apps/terminal/uterm_launcher.c \
                    apps/textedit/utextedit_launcher.c \
                    apps/explorer/explorer.c apps/versions/versions.c apps/paint/paint.c apps/photos/photos.c \
                    kernel/fs/gemfs.c kernel/fs/crc32.c kernel/fs/fat12.c \
                    kernel/fs/iso9660.c kernel/fs/fat.c kernel/fs/usb_files.c \
                    kernel/pkg/package.c kernel/setup/setup.c \
                    kernel/gfx/blend.c kernel/ui/palette.c kernel/ui/words.c \
                    kernel/ui/kit.c kernel/ui/choices.c

# Self-test image (make selftest): the kernel runs kernel/selftest.c, which
# starts the programs in userland/selftest/. Built into build/selftest/.
SELFTEST ?= 0
ifeq ($(SELFTEST),1)
    CFLAGS += -DGEMOS_SELFTEST
    RUST_EXPLORER_FLAGS := --cfg gemos_selftest
    KERNEL_C_SOURCES += kernel/selftest.c
endif

DRIVER_SOURCES := drivers/serial.c drivers/vbe.c drivers/pic.c drivers/pit.c \
                  drivers/keyboard.c drivers/mouse.c drivers/ata.c drivers/rtc.c \
                  drivers/power.c drivers/acpi.c drivers/floppy.c drivers/atapi.c drivers/pci.c \
                  drivers/ohci.c drivers/uhci.c drivers/usb.c

LIB_SOURCES := lib/string.c

# Code that runs in interrupt handlers must not touch the FPU: the FPU
# state of the interrupted task is not saved on interrupt entry.
IRQ_PATH_SOURCES := kernel/isr.c kernel/scheduler.c kernel/event.c \
                    drivers/pit.c drivers/pic.c drivers/keyboard.c \
                    drivers/mouse.c drivers/serial.c kernel/ui/textcon.c

# Userland programs embedded into the kernel image
USER_CRT0_SOURCE := $(USERLAND_DIR)/crt0.S
USRSMOKE_SOURCE := $(USERLAND_DIR)/usrsmoke.S
UTERM_SOURCES := $(USERLAND_DIR)/uterm2/main.c \
                 $(USERLAND_DIR)/uterm2/term_model.c \
                 $(USERLAND_DIR)/uterm2/term_input.c \
                 $(USERLAND_DIR)/uterm2/term_commands.c \
                 $(USERLAND_DIR)/uterm2/term_render.c
ABOUT_SOURCES := $(USERLAND_DIR)/about/main.c \
                 $(USERLAND_DIR)/about/about_state.c \
                 $(USERLAND_DIR)/about/about_render.c
UTEXTEDIT_SOURCES := $(USERLAND_DIR)/textedit/main.c \
                     $(USERLAND_DIR)/textedit/textedit_document.c \
                     $(USERLAND_DIR)/textedit/textedit_state.c \
                     $(USERLAND_DIR)/textedit/textedit_render.c

# =============================================================================
# Objects (build/obj mirrors the source tree)
# =============================================================================
obj = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(basename $(1))))

KERNEL_OBJS := $(call obj,$(KERNEL_ASM_SOURCES) $(KERNEL_C_SOURCES) \
                          $(DRIVER_SOURCES) $(LIB_SOURCES))

USER_CRT0_OBJ := $(call obj,$(USER_CRT0_SOURCE))
RUST_ABI_OBJ := $(call obj,$(RUST_DIR)/abi.c)
USER_MALLOC_OBJ := $(call obj,$(USERLAND_DIR)/common/malloc.c)
CANVAS_OBJS := $(call obj,$(USERLAND_DIR)/canvas/draw.c)
IMAGE_OBJS := $(call obj,$(USERLAND_DIR)/canvas/bmp.c $(USERLAND_DIR)/photos/image.c \
                         $(USERLAND_DIR)/photos/inflate.c $(USERLAND_DIR)/photos/png.c \
                         $(USERLAND_DIR)/photos/jpeg.c)
PAINT_OBJS := $(call obj,$(USERLAND_DIR)/paint/main.c)
PHOTOS_OBJS := $(call obj,$(USERLAND_DIR)/photos/main.c)
USRSMOKE_OBJ := $(call obj,$(USRSMOKE_SOURCE))
UTERM_OBJS := $(call obj,$(UTERM_SOURCES))
ABOUT_OBJS := $(call obj,$(ABOUT_SOURCES))
UTEXTEDIT_OBJS := $(call obj,$(UTEXTEDIT_SOURCES))
FILETEST_OBJS := $(call obj,$(USERLAND_DIR)/selftest/filetest.c \
                            $(USERLAND_DIR)/selftest/filetest_data.S)
LONGIO_OBJS := $(call obj,$(USERLAND_DIR)/selftest/longio.c)
MEMTEST_OBJS := $(call obj,$(USERLAND_DIR)/selftest/memtest.c \
                           $(USERLAND_DIR)/common/malloc.c lib/string.c)
SELFTEST_USER_OBJS := $(call obj,$(USERLAND_DIR)/selftest/faults.S \
                                 $(USERLAND_DIR)/selftest/fpucheck.S) \
                      $(FILETEST_OBJS) $(LONGIO_OBJS) \
                      $(call obj,$(USERLAND_DIR)/selftest/memtest.c \
                                 $(USERLAND_DIR)/common/malloc.c)
USER_OBJS := $(USER_CRT0_OBJ) $(USRSMOKE_OBJ) $(UTERM_OBJS) $(ABOUT_OBJS) \
             $(UTEXTEDIT_OBJS) $(CANVAS_OBJS) $(IMAGE_OBJS) $(PAINT_OBJS) $(PHOTOS_OBJS)
ifeq ($(SELFTEST),1)
    USER_OBJS += $(SELFTEST_USER_OBJS)
endif

# Binary blobs linked into the kernel. objcopy derives the symbol names from
# the file name (e.g. _binary_uterm_image_bin_start), and kernel/kernel.c,
# kernel/process.c and kernel/selftest.c refer to those names.
FONT_BLOB := $(OBJ_DIR)/blobs/ui.gfb.o
WORDS_TABLE := $(BUILD_DIR)/words/words_table.h
USER_BLOBS := $(OBJ_DIR)/blobs/usrsmoke.elf.o \
              $(OBJ_DIR)/blobs/uterm_image.bin.o \
              $(OBJ_DIR)/blobs/about_image.bin.o \
              $(OBJ_DIR)/blobs/explorer_image.bin.o \
              $(OBJ_DIR)/blobs/versions_image.bin.o \
              $(OBJ_DIR)/blobs/setup_image.bin.o \
              $(OBJ_DIR)/blobs/utextedit_image.bin.o \
              $(OBJ_DIR)/blobs/paint_image.bin.o \
              $(OBJ_DIR)/blobs/photos_image.bin.o
# The loader, for the disk of a system that is updated: a system package
# holds only the kernel (update_loader in kernel/kernel.c)
LOADER_BLOBS := $(OBJ_DIR)/blobs/boot.bin.o $(OBJ_DIR)/blobs/loader.bin.o
ifeq ($(SELFTEST),1)
    USER_BLOBS += $(OBJ_DIR)/blobs/faults.elf.o $(OBJ_DIR)/blobs/fpucheck.elf.o \
                  $(OBJ_DIR)/blobs/filetest.elf.o $(OBJ_DIR)/blobs/longio.elf.o \
                  $(OBJ_DIR)/blobs/memtest.elf.o
endif
BLOB_OBJS := $(FONT_BLOB) $(USER_BLOBS) $(LOADER_BLOBS)

DEPS := $(KERNEL_OBJS:.o=.d) $(USER_OBJS:.o=.d) $(RUST_ABI_OBJ:.o=.d)

$(call obj,$(IRQ_PATH_SOURCES)): CFLAGS += -mgeneral-regs-only
$(call obj,kernel/entry.S): CFLAGS += -DGEMOS_VERSION='"$(GEMOS_VERSION)"'
$(call obj,kernel/entry.S): VERSION

# =============================================================================
# Targets
# =============================================================================

.PHONY: all probe install-cd clean run run-setup run-cd debug info selftest rust run-rust test-rust check-cpu

# Keep intermediate files (e.g. build/uterm_image.bin) instead of deleting them
.SECONDARY:

all: $(OS_IMAGE) $(UPDATE_IMAGE) $(INSTALL_IMAGE) $(CD_IMAGE) $(RICHTEXT_PACKAGE)
install-cd: $(CD_IMAGE)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Stage 1 and stage 2 bootloader
$(BOOT_STAGE1): $(BOOT_DIR)/stage1/boot.asm | $(BUILD_DIR)
	$(AS) -f bin $< -o $@

$(BOOT_STAGE2): $(BOOT_DIR)/stage2/loader.asm | $(BUILD_DIR)
	$(AS) -f bin $< -o $@

# Objects also depend on the Makefile, so changing flags rebuilds them.
# Userland objects (listed first: GNU make 3.81 picks the first matching rule)
$(OBJ_DIR)/$(USERLAND_DIR)/%.o: $(USERLAND_DIR)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(USERLAND_CFLAGS) $(DEPFLAGS) -c $< -o $@

$(OBJ_DIR)/$(USERLAND_DIR)/%.o: $(USERLAND_DIR)/%.S Makefile
	@mkdir -p $(@D)
	$(CC) $(USERLAND_CFLAGS) $(DEPFLAGS) -c $< -o $@

# Kernel, driver and library objects
$(OBJ_DIR)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.S Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

# Userland programs. -n: no page padding in the file. The data segment
# starts on its own page in memory, but in the file it follows the code
# directly (the loader copies each segment to its address), which keeps
# programs small.
define link-user
	$(LD) -m elf_i386 -n -T $(USER_LDSCRIPT) -nostdlib $(filter %.o,$^) -o $@
	$(OBJCOPY) --strip-all $@
endef

$(BUILD_DIR)/usrsmoke.elf: $(USRSMOKE_OBJ) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/uterm.elf: $(USER_CRT0_OBJ) $(UTERM_OBJS) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/about.elf: $(USER_CRT0_OBJ) $(ABOUT_OBJS) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/utextedit.elf: $(USER_CRT0_OBJ) $(UTEXTEDIT_OBJS) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/paint.elf: $(USER_CRT0_OBJ) $(PAINT_OBJS) $(CANVAS_OBJS) $(IMAGE_OBJS) $(USER_MALLOC_OBJ) $(call obj,lib/string.c) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/photos.elf: $(USER_CRT0_OBJ) $(PHOTOS_OBJS) $(CANVAS_OBJS) $(IMAGE_OBJS) $(USER_MALLOC_OBJ) $(call obj,lib/string.c) $(USER_LDSCRIPT)
	$(link-user)

$(RUST_BUILD_DIR)/theme.rs: kernel/ui/theme.h include/gemos/signs.h Makefile
	@mkdir -p $(@D)
	awk '{ sub(/ *\/\*.*/, "") } $$1 == "#define" && $$2 ~ /^UI_/ && NF == 3 { sub(/^UI_/, "", $$2); sub(/^UI_/, "", $$3); print "pub const " $$2 ": u32 = " $$3 ";" } $$2 ~ /^GEMOS_SIGN_/ && NF == 3 { sub(/^GEMOS_/, "", $$2); print "pub const " $$2 ": u32 = " $$3 ";" }' $< include/gemos/signs.h > $@

$(RUST_SDK): $(RUST_DIR)/gemos.rs $(RUST_DIR)/window.rs $(RUST_DIR)/fs.rs $(RUST_DIR)/canvas.rs \
             $(RUST_DIR)/package.rs $(RUST_DIR)/setup.rs $(RUST_DIR)/memory.rs \
             $(RUST_BUILD_DIR)/theme.rs Makefile
	@mkdir -p $(@D)
	GEMOS_UI_THEME=$(abspath $(RUST_BUILD_DIR)/theme.rs) $(RUSTC) $(GEMOS_RUSTFLAGS) --crate-name gemos --crate-type rlib $< -o $@

$(RUST_DEMO_LIB): $(RUST_DIR)/demo.rs $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) --crate-type staticlib --extern gemos=$(RUST_SDK) $< -o $@

$(RUST_EXPLORER_LIB): $(USERLAND_DIR)/explorer/main.rs $(USERLAND_DIR)/explorer/view.rs $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) $(RUST_EXPLORER_FLAGS) --crate-name explorer \
	  --crate-type staticlib --extern gemos=$(RUST_SDK) $< -o $@

$(RUST_VERSIONS_LIB): $(USERLAND_DIR)/versions/main.rs $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) --crate-name versions \
	  --crate-type staticlib --extern gemos=$(RUST_SDK) $< -o $@

$(RUST_SETUP_LIB): $(USERLAND_DIR)/setup/main.rs $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) --crate-name setup \
	  --crate-type staticlib --extern gemos=$(RUST_SDK) $< -o $@

define link-rust
	$(LD) -m elf_i386 -n -T $(USER_LDSCRIPT) -nostdlib --gc-sections --strip-all \
	  $(filter %.o %.a,$^) -o $@
endef

RUST_RUNTIME := $(USER_CRT0_OBJ) $(RUST_ABI_OBJ) $(USER_MALLOC_OBJ) $(CANVAS_OBJS) \
                $(call obj,lib/string.c)

$(RUST_DEMO): $(RUST_RUNTIME) $(RUST_DEMO_LIB) $(USER_LDSCRIPT)
	$(link-rust)

$(RUST_BUILD_DIR)/libcanvasprobe.a: $(USERLAND_DIR)/selftest/canvas_probe.rs $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) --crate-name canvasprobe --crate-type staticlib --extern gemos=$(RUST_SDK) $< -o $@

$(BUILD_DIR)/canvasprobe.elf: $(RUST_RUNTIME) $(call obj,$(USERLAND_DIR)/selftest/canvas_abi_probe.c) $(RUST_BUILD_DIR)/libcanvasprobe.a $(USER_LDSCRIPT)
	$(link-rust)

$(RUST_BUILD_DIR)/librichtext.a: $(USERLAND_DIR)/richtext/main.rs \
                                $(wildcard $(USERLAND_DIR)/richtext/*.rs) $(RUST_SDK) Makefile
	$(RUSTC) $(GEMOS_RUSTFLAGS) --crate-name richtext --crate-type staticlib \
	  --extern gemos=$(RUST_SDK) $< -o $@

$(BUILD_DIR)/RICHTEXT.ELF: $(RUST_RUNTIME) $(RUST_BUILD_DIR)/librichtext.a $(USER_LDSCRIPT)
	$(link-rust)

$(RICHTEXT_PACKAGE): $(BUILD_DIR)/RICHTEXT.ELF $(RICHTEXT_FONTS) tools/mkgpk VERSION
	tools/mkgpk app $@ --name rich-text --title 'Rich Text' --version $(GEMOS_VERSION) \
	  --program RICHTEXT.ELF $(BUILD_DIR)/RICHTEXT.ELF $(RICHTEXT_FONTS)

# The speed probe for the GemOS 2.0 look: a package of its own, not part of
# a release. Drawing in the kernel is built with -O2, so this is too.
PROBE_PACKAGE := $(BUILD_DIR)/PROBE.GPK
PROBE_OBJ := $(call obj,$(USERLAND_DIR)/probe/main.c)
PROBE_FONT := $(BUILD_DIR)/probe/probe_font.h

probe: $(PROBE_PACKAGE)

$(PROBE_FONT): tools/bakefont docs/design/page/font.js
	@mkdir -p $(@D)
	tools/bakefont $@ font_text=hanken/13r font_strong=hanken/13s font_title=hanken/15t

$(PROBE_OBJ): $(PROBE_FONT)
$(PROBE_OBJ): USERLAND_CFLAGS += -O2 -I$(BUILD_DIR)/probe

$(BUILD_DIR)/PROBE.ELF: $(USER_CRT0_OBJ) $(PROBE_OBJ) $(CANVAS_OBJS) $(USER_MALLOC_OBJ) $(call obj,lib/string.c) $(USER_LDSCRIPT)
	$(link-user)

$(PROBE_PACKAGE): $(BUILD_DIR)/PROBE.ELF tools/mkgpk
	tools/mkgpk app $@ --name probe --title 'Speed Probe' --version 2.0.0-probe.1 \
	  --program PROBE.ELF $(BUILD_DIR)/PROBE.ELF

$(BUILD_DIR)/explorer.elf: $(RUST_RUNTIME) $(RUST_EXPLORER_LIB) $(USER_LDSCRIPT)
	$(link-rust)

$(BUILD_DIR)/versions.elf: $(RUST_RUNTIME) $(RUST_VERSIONS_LIB) $(USER_LDSCRIPT)
	$(link-rust)

$(BUILD_DIR)/setup.elf: $(RUST_RUNTIME) $(RUST_SETUP_LIB) $(USER_LDSCRIPT)
	$(link-rust)

# The system disk with the demo and a text file on GemFS
$(RUST_DATA_IMAGE): $(OS_IMAGE) $(RUST_DEMO) $(RUST_DIR)/example.txt tools/mkgemfs Makefile
	@set -eu; disk=$$(mktemp "$@.XXXXXXXX"); trap 'rm -f "$$disk"' EXIT; \
	  cp $(OS_IMAGE) "$$disk"; \
	  tools/mkgemfs put "$$disk" $(RUST_DEMO) /RUSTDEMO.ELF; \
	  tools/mkgemfs put "$$disk" $(RUST_DIR)/example.txt '/Rust example.txt'; \
	  mv "$$disk" "$@"

rust: $(RUST_DATA_IMAGE)

run-rust: $(RUST_DATA_IMAGE)
	$(QEMU) -drive file=$(RUST_DATA_IMAGE),if=ide,format=raw,snapshot=on -boot c \
	  -serial stdio -m 128M

test-rust: $(RUST_DATA_IMAGE)
	QEMU="$(QEMU)" python3 tools/test_rust_userland.py --image $(RUST_DATA_IMAGE) \
	  --out $(RUST_BUILD_DIR)/smoke

$(BUILD_DIR)/%_image.bin: $(BUILD_DIR)/%.elf
	cp $< $@

$(BUILD_DIR)/faults.elf: $(OBJ_DIR)/$(USERLAND_DIR)/selftest/faults.o $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/fpucheck.elf: $(OBJ_DIR)/$(USERLAND_DIR)/selftest/fpucheck.o $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/filetest.elf: $(USER_CRT0_OBJ) $(FILETEST_OBJS) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/longio.elf: $(USER_CRT0_OBJ) $(LONGIO_OBJS) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/taskload.elf: $(USER_CRT0_OBJ) $(call obj,$(USERLAND_DIR)/selftest/task_load.c) $(USER_LDSCRIPT)
	$(link-user)

$(BUILD_DIR)/memtest.elf: $(USER_CRT0_OBJ) $(MEMTEST_OBJS) $(USER_LDSCRIPT)
	$(link-user)

# What the interface says, in Polish
$(WORDS_TABLE): assets/words.tsv tools/mkwords
	@mkdir -p $(@D)
	tools/mkwords $< $@

$(call obj,kernel/ui/words.c): $(WORDS_TABLE)
$(call obj,kernel/ui/words.c): CFLAGS += -I$(BUILD_DIR)/words
$(call obj,apps/system/settings.c): CFLAGS += -DGEMOS_VERSION='"$(GEMOS_VERSION)"'

# Blobs. The font is converted from inside assets/ so its symbols stay
# _binary_ui_gfb_start/_end.
$(FONT_BLOB): assets/ui.gfb
	@mkdir -p $(@D)
	cd $(<D) && $(OBJCOPY) -I binary -O elf32-i386 -B i386 $(<F) $(abspath $@)

$(OBJ_DIR)/blobs/%.o: $(BUILD_DIR)/% Makefile
	@mkdir -p $(@D)
	cd $(BUILD_DIR) && $(OBJCOPY) -I binary -O elf32-i386 -B i386 $* $(abspath $@)

# Kernel
$(KERNEL_ELF): $(KERNEL_OBJS) $(BLOB_OBJS) linker.ld
	$(LD) $(LDFLAGS) $(KERNEL_OBJS) $(BLOB_OBJS) -o $@

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

# System disk (16 MB), always written from scratch so nothing from an older
# build survives (kernel/include/boot_layout.h):
#   Sector 0:          Stage 1 (446 bytes) and the MBR partition table
#   Sectors 1-32:      Stage 2 (16 KB)
#   Sectors 33-8159:   Kernel; stage 2 reads its size from the header at
#                      offset 4 of kernel.bin ("GEMK" + byte count + version,
#                      kernel/entry.S)
#   Sectors 8160-8191: Stage 2 again, once an update has brought a new one
#   Sector 8192-:      partition 1, GemFS (type 0x7F), made by tools/mkgemfs
DISK_SECTORS := 32768
BOOT_AREA_SECTORS := 8192
STAGE2_SECTORS := 32
GEMFS_FORMAT_FLAGS :=
ifeq ($(SELFTEST),1)
    # room for the big files of kernel/selftest.c; GemFS v3, which the
    # self-test turns into v4 when it writes the first of them
    DISK_SECTORS := 131072
    GEMFS_FORMAT_FLAGS := --gemfs-version 3
endif
KERNEL_START_SECTOR := $(shell sed -n 's/^KERNEL_START_SECTOR[[:space:]]*equ[[:space:]]*\([0-9][0-9]*\).*/\1/p' $(BOOT_DIR)/stage2/loader.asm)
ifeq ($(KERNEL_START_SECTOR),)
    $(error Cannot read KERNEL_START_SECTOR from $(BOOT_DIR)/stage2/loader.asm)
endif

# kernel.bin must start with the header and fit in the boot area
define check-kernel-image
	@size=$$(wc -c < $(KERNEL_BIN)); \
	magic=$$(od -An -c -j4 -N4 $(KERNEL_BIN) | tr -d ' '); \
	header=$$(od -An -tu4 -j8 -N4 $(KERNEL_BIN) | tr -d ' '); \
	if [ "$$magic" != "GEMK" ] || [ "$$header" != "$$size" ]; then \
	  echo "error: $(KERNEL_BIN) header says '$$magic' $$header bytes, the file has $$size bytes." >&2; \
	  echo "       kernel/entry.S must be linked first and linker.ld must end the image after .data." >&2; \
	  exit 1; \
	fi; \
	max=$$(( ($(BOOT_AREA_SECTORS) - $(STAGE2_SECTORS) - $(KERNEL_START_SECTOR)) * 512 )); \
	if [ $$size -gt $$max ]; then \
	  echo "error: $(KERNEL_BIN) is $$size bytes, the boot area has room for $$max." >&2; \
	  exit 1; \
	fi
endef

# Stage 1 keeps the partition table (bytes 446-509) and the signature
define write-boot-area
	dd if=$(BOOT_STAGE1) of=$(1) conv=notrunc bs=446 count=1 2>/dev/null
	dd if=$(BOOT_STAGE2) of=$(1) conv=notrunc bs=512 seek=1 2>/dev/null
	dd if=$(KERNEL_BIN) of=$(1) conv=notrunc bs=512 seek=$(KERNEL_START_SECTOR) 2>/dev/null
endef

$(OS_IMAGE): $(BOOT_STAGE1) $(BOOT_STAGE2) $(KERNEL_BIN) tools/mkgemfs
	$(check-kernel-image)
	@echo "Creating disk image..."
	@rm -f $@ $@.tmp
	tools/mkgemfs format $@.tmp --size $$(( $(DISK_SECTORS) * 512 )) \
	  --boot-area $(BOOT_AREA_SECTORS) --label "GemOS" $(GEMFS_FORMAT_FLAGS) \
	  >/dev/null
	$(call write-boot-area,$@.tmp)
	@mv $@.tmp $@
	@echo "Disk image created: $@"
	@echo "  Stage 1: $$(wc -c < $(BOOT_STAGE1) | tr -d ' ') bytes"
	@echo "  Stage 2: $$(wc -c < $(BOOT_STAGE2) | tr -d ' ') bytes"
	@echo "  Kernel:  $$(wc -c < $(KERNEL_BIN) | tr -d ' ') bytes (GemOS $(GEMOS_VERSION))"

# The disk of make run: made once from the system disk; later only its boot
# area is replaced, so the files on it stay. Delete it to start over.
$(DISK_IMAGE): $(OS_IMAGE)
	@if [ -f $@ ]; then \
	  dd if=$(OS_IMAGE) of=$@ conv=notrunc bs=446 count=1 2>/dev/null && \
	  dd if=$(OS_IMAGE) of=$@ conv=notrunc bs=512 skip=1 seek=1 \
	    count=$$(( $(BOOT_AREA_SECTORS) - 1 )) 2>/dev/null && \
	  echo "Boot area of $@ updated"; \
	else cp $(OS_IMAGE) $@ && echo "Created $@"; fi

# The system package (tools/mkgpk) on a FAT12 floppy (tools/mkfloppy): what
# Version Manager installs from drive A
$(SYSTEM_PACKAGE): $(KERNEL_BIN) tools/mkgpk
	tools/mkgpk system $@ $(KERNEL_BIN)

$(UPDATE_IMAGE): $(SYSTEM_PACKAGE) tools/mkfloppy
	tools/mkfloppy $@ $(SYSTEM_PACKAGE) --label "GEMOS" --force

# The install floppy (1.44 MB, docs/INSTALL.md): the boot area of the
# system disk on a floppy, stage 1 in sector 0 (without a partition
# table), stage 2 in sectors 1-32 and the kernel from sector 33. Started
# from it, GemOS runs in setup mode and GemOS Setup copies these sectors
# to the disk it is told to use.
FLOPPY_SECTORS := 2880

$(INSTALL_IMAGE): $(BOOT_STAGE1) $(BOOT_STAGE2) $(KERNEL_BIN)
	$(check-kernel-image)
	@size=$$(wc -c < $(KERNEL_BIN)); \
	max=$$(( ($(FLOPPY_SECTORS) - $(KERNEL_START_SECTOR)) * 512 )); \
	if [ $$size -gt $$max ]; then \
	  echo "error: $(KERNEL_BIN) is $$size bytes, the install floppy has room for $$max." >&2; \
	  exit 1; \
	fi
	@rm -f $@ $@.tmp
	dd if=/dev/zero of=$@.tmp bs=512 count=$(FLOPPY_SECTORS) 2>/dev/null
	dd if=$(BOOT_STAGE1) of=$@.tmp conv=notrunc bs=512 count=1 2>/dev/null
	dd if=$(BOOT_STAGE2) of=$@.tmp conv=notrunc bs=512 seek=1 2>/dev/null
	dd if=$(KERNEL_BIN) of=$@.tmp conv=notrunc bs=512 seek=$(KERNEL_START_SECTOR) 2>/dev/null
	@mv $@.tmp $@
	@echo "Install floppy created: $@"

# The ISO's BIOS boot image and the HDD boot area written by Setup are
# separate. Neither target uses the legacy install floppy.
$(CD_BOOTSTRAP): $(BOOT_DIR)/cdrom/boot.asm | $(BUILD_DIR)
	$(AS) -f bin $< -o $@

$(CD_STAGE2): $(BOOT_DIR)/stage2/loader.asm | $(BUILD_DIR)
	$(AS) -D ELTORITO_CD=1 -f bin $< -o $@

$(CD_BOOT_IMAGE): $(CD_BOOTSTRAP) $(CD_STAGE2) $(KERNEL_BIN)
	$(check-kernel-image)
	cat $^ > $@.tmp
	mv $@.tmp $@

$(CD_INSTALL_AREA): $(BOOT_STAGE1) $(BOOT_STAGE2) $(KERNEL_BIN)
	$(check-kernel-image)
	cat $(BOOT_STAGE1) $(BOOT_STAGE2) > $@.tmp
	dd if=$(KERNEL_BIN) of=$@.tmp bs=512 seek=$(KERNEL_START_SECTOR) conv=sync,notrunc status=none
	mv $@.tmp $@

CD_FILES := $(SYSTEM_PACKAGE) README.TXT=tools/release/cd-readme.txt \
            LICENSE.TXT=LICENSE OFL.TXT=assets/OFL.txt

$(CD_IMAGE): $(CD_BOOT_IMAGE) $(CD_INSTALL_AREA) $(SYSTEM_PACKAGE) tools/mkiso \
             tools/release/cd-readme.txt LICENSE assets/OFL.txt
	tools/mkiso $@ --boot-no-emulation $(CD_BOOT_IMAGE) INSTALL.IMG=$(CD_INSTALL_AREA) $(CD_FILES)
	@echo "Install CD created: $@"

# Install GemOS in QEMU: the install floppy and an empty 64 MB disk
# (build/setup-disk.img, kept). The BIOS tries the disk first, so once
# GemOS is installed the same command starts it from the disk.
SETUP_DISK := $(BUILD_DIR)/setup-disk.img

run-setup: $(INSTALL_IMAGE)
	@[ -f $(SETUP_DISK) ] || { truncate -s 64M $(SETUP_DISK) && echo "Created $(SETUP_DISK)"; }
	$(QEMU) -drive file=$(SETUP_DISK),if=ide,index=0,format=raw \
	  -drive file=$(INSTALL_IMAGE),if=floppy,index=0,format=raw \
	  -boot order=ca -serial stdio -m 128M

# The same from the install CD, on the secondary channel like a laptop's
# CD drive. Setup opens the drive after the install, so the next start
# comes from the disk.
run-cd: $(CD_IMAGE)
	@[ -f $(SETUP_DISK) ] || { truncate -s 64M $(SETUP_DISK) && echo "Created $(SETUP_DISK)"; }
	$(QEMU) -drive file=$(SETUP_DISK),if=ide,index=0,format=raw \
	  -drive file=$(CD_IMAGE),if=ide,index=2,media=cdrom,format=raw \
	  -boot order=cd -serial stdio -m 128M

# Run in QEMU. Drive A is there even without FLOPPY, empty, so the QEMU
# monitor can put a floppy in later (change floppy0 build/update.img).
ifneq ($(FLOPPY),)
    FLOPPY_DRIVE := -drive file=$(FLOPPY),if=floppy,format=raw
else
    FLOPPY_DRIVE := -drive if=floppy,index=0
endif

run: $(DISK_IMAGE)
	$(QEMU) -drive file=$(DISK_IMAGE),if=ide,index=0,format=raw -boot c \
	  $(FLOPPY_DRIVE) -serial stdio -m 128M

# Debug mode (pause at start, enable GDB)
debug: $(DISK_IMAGE)
	$(QEMU) -drive file=$(DISK_IMAGE),if=ide,index=0,format=raw -boot c \
	  $(FLOPPY_DRIVE) -serial stdio -m 128M -S -s

# The kernel and every program in the image run on a Pentium-class CPU:
# no CMOV, FCMOV, FCOMI or long NOPs (tools/check-i586)
check-cpu: $(KERNEL_ELF) $(BUILD_DIR)/usrsmoke.elf $(BUILD_DIR)/uterm.elf \
           $(BUILD_DIR)/about.elf $(BUILD_DIR)/utextedit.elf \
           $(BUILD_DIR)/explorer.elf $(BUILD_DIR)/versions.elf $(BUILD_DIR)/setup.elf \
           $(BUILD_DIR)/paint.elf $(BUILD_DIR)/photos.elf $(BUILD_DIR)/RICHTEXT.ELF
	tools/check-i586 $^

# Self-test image: the same build with SELFTEST=1 in build/selftest/
selftest:
	$(MAKE) --no-print-directory SELFTEST=1 BUILD_DIR=$(BUILD_DIR)/selftest \
	  $(BUILD_DIR)/selftest/gemos.img

# Clean build artifacts
clean:
	rm -rf $(BUILD_DIR)

# Show info
info:
	@echo "Toolchain:"
	@echo "  CC = $(CC)"
	@echo "  LD = $(LD)"
	@echo "  AS = $(AS)"
	@echo "  Cross-compile = $(CROSS_COMPILE)"
	@echo ""
	@echo "Objects:"
	@echo "  $(KERNEL_OBJS) $(BLOB_OBJS)"

-include $(DEPS)
