; =============================================================================
; GemOS Stage 2 Bootloader
; =============================================================================
;
; Memory Layout (Real Mode):
;   0x0000:0x7E00 - Stage 2 code and data, incl. the boot info block (16KB)
;   0x0000:0xBE00 - End of Stage 2
;   0x2000:0x0000 - Disk read buffer (32KB); every chunk is copied to 1 MB
;                   right away in unreal mode
;
; Memory Layout (Protected Mode):
;   0x00100000    - Kernel Code (1MB)
;   0x0009F000    - Kernel Stack (Top, grows down)
;
; The kernel starts with EBX pointing to the boot info block (boot_info
; below, boot_info_t in kernel/include/boot_info.h).
; =============================================================================

[BITS 16]
[ORG 0x7E00]

; -----------------------------------------------------------------------------
; Constants
; -----------------------------------------------------------------------------
STAGE2_SECTORS      equ 32          ; Size of Stage 2 in sectors (must match Stage 1)
KERNEL_START_SECTOR equ 33          ; Kernel starts after Stage 1 (1) + Stage 2 (32)
KERNEL_MAGIC        equ 0x4B4D4547  ; "GEMK": header in kernel/entry.S
KERNEL_MAX_SECTORS  equ 8192 - 32 - 33 ; the boot area in front of the GemFS
                                    ; partition, without Stage 2's second
                                    ; home (kernel/include/boot_layout.h)
BUFFER_SEG          equ 0x2000      ; read buffer at 0x20000 (64 KB aligned,
                                    ; so no floppy DMA crosses a 64 KB line)
%ifdef ELTORITO_CD
MEDIA_SHIFT         equ 11          ; CD blocks
%else
MEDIA_SHIFT         equ 9           ; disk sectors
%endif
CHUNK_SECTORS       equ 32768 >> MEDIA_SHIFT
READ_RETRIES        equ 3
E820_CALLS          equ 128         ; INT 15h calls for the memory map, at most

A20_CHECKS          equ 20000       ; looks at the A20 line, 1 us or more each
KBC_WAITS           equ 60000       ; reads of the keyboard controller's status
KBC_NONE            equ 32          ; this many times FFh: there is none

; What Stage 1 leaves in memory: its loader record (boot/stage1/boot.asm)
LOADER_RECORD       equ 0x7C00 + 424
LOADER_RECORD_MAGIC equ 0x4C4D4547  ; "GEML"

; Raise it whenever this loader changes. The kernel logs it, and it is in the
; first line on the screen.
%define LOADER_REVISION 2
%defstr LOADER_REVISION_TEXT LOADER_REVISION

PROTECTED_MODE_BASE equ 0x100000    ; 1MB - where kernel will be in PM

; -----------------------------------------------------------------------------
; Stage 2 Entry Point
; -----------------------------------------------------------------------------
stage2_start:
    ; Save boot drive number (passed in DL from Stage 1)
    mov [boot_drive_saved], dl
    mov [bi_boot_drive], dl
%ifdef ELTORITO_CD
    mov [cd_kernel_lba], ebp       ; from the no-emulation bootstrap
    mov dword [bi_boot_cd], 2
%else
    cmp dword [LOADER_RECORD], LOADER_RECORD_MAGIC
    jne .no_record
    mov eax, [LOADER_RECORD + 4]    ; the sector this loader was read from
    mov [bi_loader_lba], eax
.no_record:
    call check_cd
%endif

    ; Every step says its name before it starts: when a machine stops here,
    ; the last words on the screen are the step that did not end.
    mov si, msg_stage2
    call print_string

    ; Step 1: Enable A20 line
    mov si, msg_a20
    call print_string
    call enable_a20             ; SI = how
    call print_string

    ; Step 2: Get memory map
    mov si, msg_memmap
    call print_string
    call get_memory_map
    mov si, msg_ok
    call print_string

    ; Step 3: Load the kernel, a dot for every chunk
    mov si, msg_kernel
    call print_string
    call load_kernel
    mov si, msg_ok
    call print_string

    ; Step 4: the VGA BIOS 8x16 font, for the kernel's text console
    ; (INT 10h AX=1130h BH=06h: ES:BP, CX = bytes per character)
    mov si, msg_video
    call print_string
    push bp
    mov ax, 0x1130
    mov bh, 0x06
    int 0x10
    xor eax, eax
    mov ax, es
    shl eax, 4
    movzx ebx, bp
    add eax, ebx                ; 0 if the BIOS has none
    mov [bi_font_8x16], eax
    pop bp

    ; Step 5: Set up VBE graphics mode. The text screen is gone then.
    xor ax, ax
    mov es, ax                  ; Reset ES for VBE calls (ES:DI)
    call setup_vbe

    ; Step 6: Switch to Protected Mode
    cli                         ; Disable interrupts
    lgdt [gdt_descriptor]       ; Load GDT
    
    ; Enable Protected Mode (set PE bit in CR0)
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    
    ; Far jump to flush pipeline and enter 32-bit code
    jmp 0x08:protected_mode_entry

; =============================================================================
; A20 line. Many machines start with it on, so look before touching anything.
; Then the BIOS, which knows its own machine; the keyboard controller, the
; oldest way; and port 92h. No step waits for ever: a machine may have no
; keyboard controller, and a BIOS that stands in for it, so that a USB
; keyboard works, may not answer.
; Returns SI = what to say, and the way in bi_a20_method (1-4).
; =============================================================================
enable_a20:
    mov bx, a20_ways
.look:
    inc dword [bi_a20_method]
    mov si, [bx]
    call check_a20
    jnz .on
    mov ax, [bx + 2]
    test ax, ax
    jz .failed
    push bx
    call ax
    pop bx
    add bx, 4
    jmp .look
.on:
    ret
.failed:
    mov si, msg_failed
    call print_string
    jmp halt

; What to say if A20 is on now, and what to try if it is not
a20_ways:
    dw msg_a20_was_on,   a20_bios
    dw msg_a20_bios,     a20_keyboard
    dw msg_a20_keyboard, a20_fast
    dw msg_a20_fast,     0

; ZF clear if the line is on. With the line off, FFFF:0510 (1 MB + 0500h) is
; the same byte as 0000:0500. A chipset may need a moment to switch it, so
; this looks again for a while before it says no.
check_a20:
    push ds
    push es
    cli
    xor ax, ax
    mov es, ax
    dec ax
    mov ds, ax
    mov cx, A20_CHECKS
.look:
    mov al, [es:0x0500]
    mov ah, [0x0510]
    mov byte [es:0x0500], 0x00
    mov byte [0x0510], 0xFF
    out 0x80, al                ; a pause of about 1 us
    cmp byte [es:0x0500], 0xFF  ; equal: that write wrapped, the line is off
    mov [0x0510], ah            ; (mov, loop, sti and pop keep the flags)
    mov [es:0x0500], al
    loope .look
    sti
    pop es
    pop ds
    ret

a20_bios:
    mov ax, 0x2401
    int 0x15
    ret

; The output port of the keyboard controller, whose bit 1 is A20: command
; D1h, then the new value. DFh is the usual one; bit 0 clear would reset the
; machine. Command FFh pulses no line; it ends the sequence for chipsets that
; watch for it while they emulate a keyboard. The port is not read first: with
; interrupts on, the BIOS could take the answer for a key, and the loader
; would wait for one that never comes.
a20_keyboard:
    cli
    call kbc_ready
    jc .out
    mov al, 0xD1
    out 0x64, al
    call kbc_ready
    jc .out
    mov al, 0xDF
    out 0x60, al
    call kbc_ready
    jc .out
    mov al, 0xFF
    out 0x64, al
    call kbc_ready
.out:
    sti
    ret

; Wait until the keyboard controller takes a byte, dropping any it holds.
; CF set: it did not within KBC_WAITS (0.1 s or more), or there is none.
kbc_ready:
    mov cx, KBC_WAITS
    mov dl, KBC_NONE
.wait:
    out 0x80, al
    in al, 0x64
    cmp al, 0xFF
    jne .there
    dec dl
    jz .none
.there:
    test al, 1                  ; a key, or an answer nobody asked for
    jz .no_byte
    in al, 0x60
    jmp .again
.no_byte:
    test al, 2                  ; clears CF
    jz .ready
.again:
    loop .wait
.none:
    stc
.ready:
    ret

a20_fast:
    in al, 0x92
    cmp al, 0xFF                ; no such port
    je .out
    or al, 2
    and al, 0xFE                ; bit 0 resets the machine
    out 0x92, al
.out:
    ret

; =============================================================================
; Memory Map (E820)
; =============================================================================
get_memory_map:
    mov di, bi_e820             ; Destination: boot info entries
    xor ebx, ebx                ; Continuation value
    mov word [e820_left], E820_CALLS

.loop:
    dec word [e820_left]        ; a BIOS that never says "the last one"
    jz .done
    mov dword [di + 20], 1      ; ACPI 3.0 attributes: valid, if not returned
    mov eax, 0xE820             ; Function number
    mov ecx, 24                 ; Buffer size
    mov edx, 0x534D4150         ; 'SMAP' signature
    int 0x15

    jc .done                    ; Error or end
    cmp eax, 0x534D4150         ; Verify signature
    jne .done

    mov eax, [di + 8]           ; skip empty entries
    or eax, [di + 12]
    jz .next

    add di, 24                  ; Next entry
    inc dword [bi_e820_count]
    cmp dword [bi_e820_count], BOOT_INFO_E820_MAX
    je .done

.next:
    test ebx, ebx               ; Continue if ebx != 0
    jnz .loop

.done:
    ret

; =============================================================================
; VBE Graphics Mode Setup: the best mode from vbe_preferred that the card
; offers with a linear framebuffer and direct colour in one of the layouts
; the kernel draws (drivers/vbe.c): 32 bpp (x8r8g8b8), 24 bpp (r8g8b8) or
; 16 bpp (r5g6b5). Any 32-bit mode beats any 24-bit one, which beats any
; 16-bit one; within a depth, the order of vbe_preferred decides. A 2 MB
; card of the late 90s gets 800x600 in 32 bits, or 24, or 16.
; =============================================================================
setup_vbe:
    mov dword [vbe_info], 'VBE2'    ; ask for the VBE 2.0+ info block
    mov ax, 0x4F00
    mov di, vbe_info
    int 0x10
    cmp ax, 0x004F
    jne .vbe_error

    mov word [vbe_best_mode], 0xFFFF
    mov byte [vbe_best_rank], VBE_PREFERRED_COUNT * 3

    ; Offset 14: DWORD VideoModePtr (Far Pointer: Offset:Segment)
    mov si, [vbe_info + 14]
    mov ax, [vbe_info + 16]
    mov [vbe_list_seg], ax

.mode_loop:
    mov es, [vbe_list_seg]
    mov cx, [es:si]                 ; mode number
    cmp cx, 0xFFFF                  ; end of list
    je .scan_done
    add si, 2
    push si

    xor ax, ax
    mov es, ax
    mov ax, 0x4F01
    mov di, vbe_mode_info
    push cx
    int 0x10
    pop cx
    cmp ax, 0x004F
    jne .next_mode

    ; Offset 0: ModeAttributes, bit 0 = supported, bit 7 = linear framebuffer
    mov ax, [vbe_mode_info]
    and ax, 0x0081
    cmp ax, 0x0081
    jne .next_mode
    ; Offset 27: MemoryModel 6 = direct colour
    cmp byte [vbe_mode_info + 27], 6
    jne .next_mode
    ; Offset 25: BitsPerPixel; offsets 31-36: red, green, blue mask size
    ; and position. BL = the first rank of this depth.
    mov si, vbe_layout_32
    xor bl, bl
    cmp byte [vbe_mode_info + 25], 32
    je .layout
    mov si, vbe_layout_24
    mov bl, VBE_PREFERRED_COUNT
    cmp byte [vbe_mode_info + 25], 24
    je .layout
    mov si, vbe_layout_16
    mov bl, VBE_PREFERRED_COUNT * 2
    cmp byte [vbe_mode_info + 25], 16
    jne .next_mode
.layout:
    push cx
    push di
    mov di, vbe_mode_info + 31
    mov cx, 6
    cld
    repe cmpsb
    pop di
    pop cx
    jne .next_mode

    ; Offsets 18/20: XResolution/YResolution. Rank = first rank of the
    ; depth + position in the list.
    mov ax, [vbe_mode_info + 18]
    mov dx, [vbe_mode_info + 20]
    xor bh, bh
    mov di, vbe_preferred
.rank_loop:
    cmp di, vbe_preferred_end
    jae .next_mode                  ; not a resolution in the list
    cmp bl, [vbe_best_rank]
    jae .next_mode                  ; no better than the best so far
    cmp ax, [di]
    jne .rank_next
    cmp dx, [di + 2]
    jne .rank_next
    mov [vbe_best_rank], bl
    mov [vbe_best_mode], cx
    jmp .next_mode
.rank_next:
    add di, 4
    inc bx
    jmp .rank_loop

.next_mode:
    pop si
    jmp .mode_loop

.scan_done:
    xor ax, ax
    mov es, ax
    mov cx, [vbe_best_mode]
    cmp cx, 0xFFFF
    je .vbe_error

    ; mode info of the chosen mode, then set it with the LFB bit (0x4000)
    mov ax, 0x4F01
    mov di, vbe_mode_info
    push cx
    int 0x10
    pop cx
    cmp ax, 0x004F
    jne .vbe_error

    mov [bi_vbe_mode], cx
    mov bx, cx
    or bx, 0x4000
    mov ax, 0x4F02
    int 0x10
    cmp ax, 0x004F
    jne .vbe_error

    ; hand the mode info to the kernel
    cld
    mov si, vbe_mode_info
    mov di, bi_vbe_mode_info
    mov cx, 256
    rep movsb
    ret

.vbe_error:
    mov si, msg_failed
    call print_string
    jmp halt

; =============================================================================
; A CD that the BIOS starts as a floppy (El Torito floppy emulation) answers
; INT 13h AX=4B01h for the emulated drive with its specification packet
; (13h bytes, the first one is the size). A real floppy or a BIOS without
; El Torito returns CF set. The kernel then reads the install files from
; the CD instead of drive A.
; =============================================================================
check_cd:
    cmp byte [boot_drive_saved], 0x80
    jae .done                   ; hard disks are never emulated here
    mov byte [cd_spec], 0
    mov ax, 0x4B01
    mov dl, [boot_drive_saved]
    mov si, cd_spec
    stc
    int 0x13
    jc .done
    cmp byte [cd_spec], 0x13
    jne .done
    mov dword [bi_boot_cd], 1
.done:
    ret

; =============================================================================
; Disk access: INT 13h extensions (LBA) if the BIOS has them for the boot
; drive (hard disks), CHS with the geometry from AH=08h otherwise (floppies)
; =============================================================================
disk_init:
%ifdef ELTORITO_CD
    mov byte [disk_use_lba], 1    ; the bootstrap just used AH=42h on this CD
    ret
%else
    mov byte [disk_use_lba], 0
    mov ah, 0x41
    mov bx, 0x55AA
    mov dl, [boot_drive_saved]
    int 0x13
    jc .chs
    cmp bx, 0xAA55
    jne .chs
    test cx, 1                  ; fixed disk access subset (AH=42h)
    jz .chs
    mov byte [disk_use_lba], 1
    ret
.chs:
    push es
    mov ah, 0x08
    mov dl, [boot_drive_saved]
    xor di, di                  ; ES:DI = 0 works around some BIOSes
    mov es, di
    int 0x13
    pop es
    jc .floppy
    and cx, 0x3F                ; CL[5:0] = sectors per track
    jz .floppy
    mov [disk_spt], cx
    mov dl, dh                  ; DH = last head
    xor dh, dh
    inc dx
    mov [disk_heads], dx
    ret
.floppy:
    ; some BIOSes do not answer AH=08h for a floppy emulated from a CD:
    ; a floppy drive without an answer is a 1.44 MB one
    cmp byte [boot_drive_saved], 0x80
    jae disk_error
    mov word [disk_spt], 18
    mov word [disk_heads], 2
    ret
%endif

; Read CX sectors (1..CHUNK_SECTORS) starting at LBA EAX into BUFFER_SEG:0.
read_sectors:
    cmp byte [disk_use_lba], 0
    je .chs
    mov word [dap_offset], 0
    mov word [dap_segment], BUFFER_SEG
    mov [dap_lba], eax
    mov dword [dap_lba + 4], 0
    mov [read_count], cx
    mov di, READ_RETRIES
.lba_retry:
    mov cx, [read_count]
    mov [dap_count], cx         ; a failed read may have changed it
    mov si, dap
    mov ah, 0x42
    mov dl, [boot_drive_saved]
    int 0x13
    jnc .done
    call reset_disk
    dec di
    jnz .lba_retry
    jmp disk_error
.chs:
    push es
    mov bx, BUFFER_SEG
    mov es, bx
    xor bx, bx
.chs_next:
    push eax
    push cx
    call read_chs_sector
    pop cx
    pop eax
    inc eax
    add bx, 512
    loop .chs_next
    pop es
.done:
    ret

; Read LBA AX (below 65536) into ES:BX with CHS.
read_chs_sector:
    xor dx, dx
    div word [disk_spt]         ; AX = track, DX = sector - 1
    inc dx
    mov cl, dl                  ; CL[5:0] = sector
    xor dx, dx
    div word [disk_heads]       ; AX = cylinder, DX = head
    mov ch, al                  ; CH = cylinder bits 0-7
    shl ah, 6
    or cl, ah                   ; CL[7:6] = cylinder bits 8-9
    mov dh, dl                  ; DH = head
    mov dl, [boot_drive_saved]
    mov di, READ_RETRIES
.retry:
    mov ax, 0x0201              ; read 1 sector
    int 0x13
    jnc .ok
    call reset_disk
    dec di
    jnz .retry
    jmp disk_error
.ok:
    ret

; Reset the disk controller before a retry (keeps all registers but AX).
reset_disk:
    push dx
    xor ah, ah
    mov dl, [boot_drive_saved]
    int 0x13
    pop dx
    ret

; Copy ECX dwords from linear ESI to linear EDI (above 1 MB) in unreal
; mode: DS/ES get 4 GB limits from a short trip through protected mode.
; Interrupts stay off until the copy is done, so no BIOS code can reload
; the segment limits in between.
copy_high:
    cli
    push ds
    push es
    lgdt [gdt_descriptor]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp .pm
.pm:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov eax, cr0
    and al, 0xFE
    mov cr0, eax
    jmp .rm
.rm:
    xor ax, ax
    mov ds, ax
    mov es, ax
    cld
    a32 rep movsd
    pop es
    pop ds
    sti
    ret

; =============================================================================
; Load Kernel: header first, then the image in chunks to 1 MB
; =============================================================================
load_kernel:
    call disk_init

    ; kernel header (kernel/entry.S): magic at +4, image bytes at +8
%ifdef ELTORITO_CD
    mov eax, [cd_kernel_lba]
%else
    mov eax, KERNEL_START_SECTOR
%endif
    mov cx, 1
    call read_sectors
    push ds
    mov ax, BUFFER_SEG
    mov ds, ax
    mov eax, [4]
    mov ecx, [8]
    pop ds
    cmp eax, KERNEL_MAGIC
    jne .bad_header
    test ecx, ecx
    jz .bad_header
    mov [bi_kernel_bytes], ecx
%ifdef ELTORITO_CD
    cmp ecx, KERNEL_MAX_SECTORS * 512
    ja .bad_header
    add ecx, (1 << MEDIA_SHIFT) - 1
    shr ecx, MEDIA_SHIFT
%else
    add ecx, 511
    shr ecx, 9
    cmp ecx, KERNEL_MAX_SECTORS
    ja .bad_header
%endif
    mov [load_left], cx
%ifdef ELTORITO_CD
    mov eax, [cd_kernel_lba]
    mov [load_lba], eax
%else
    mov dword [load_lba], KERNEL_START_SECTOR
%endif
    mov dword [load_dest], PROTECTED_MODE_BASE

.chunk:
    mov cx, [load_left]
    cmp cx, CHUNK_SECTORS
    jbe .read
    mov cx, CHUNK_SECTORS
.read:
    mov [load_chunk], cx
    mov eax, [load_lba]
    call read_sectors

    movzx ecx, word [load_chunk]
    shl ecx, MEDIA_SHIFT - 2    ; media blocks -> dwords
    mov esi, BUFFER_SEG * 16
    mov edi, [load_dest]
    call copy_high
    mov [load_dest], edi
    mov si, msg_dot
    call print_string

    movzx eax, word [load_chunk]
    add [load_lba], eax
    sub [load_left], ax
    jnz .chunk
    ret

.bad_header:
    mov si, msg_bad_header
    call print_string
    jmp halt

disk_error:
    mov si, msg_failed
    call print_string
    jmp halt

; =============================================================================
; Print String (Real Mode)
; =============================================================================
print_string:
    pusha
.loop:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    mov bh, 0
    int 0x10
    jmp .loop
.done:
    popa
    ret

; =============================================================================
; Halt
; =============================================================================
halt:
    cli
    hlt
    jmp halt

; =============================================================================
; GDT (Global Descriptor Table)
; =============================================================================
gdt_start:

gdt_null:                       ; Null descriptor (required)
    dq 0

gdt_code:                       ; Code segment descriptor
    dw 0xFFFF                   ; Limit (bits 0-15)
    dw 0                        ; Base (bits 0-15)
    db 0                        ; Base (bits 16-23)
    db 10011010b                ; Access: present, ring 0, code, readable
    db 11001111b                ; Flags: 4KB granularity, 32-bit
    db 0                        ; Base (bits 24-31)

gdt_data:                       ; Data segment descriptor
    dw 0xFFFF
    dw 0
    db 0
    db 10010010b                ; Access: present, ring 0, data, writable
    db 11001111b
    db 0

gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1  ; Size
    dd gdt_start                ; Address

; Segment selectors
CODE_SEG equ gdt_code - gdt_start
DATA_SEG equ gdt_data - gdt_start

; =============================================================================
; Protected Mode Entry (32-bit)
; =============================================================================
[BITS 32]
protected_mode_entry:
    ; Set up segment registers for Protected Mode
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    
    ; The kernel is already at 1 MB (load_kernel). Stack below the EBDA.
    mov esp, 0x9F000

    ; Jump to kernel! EBX = boot info block
    mov ebx, boot_info
    jmp PROTECTED_MODE_BASE

; =============================================================================
; Data Section
; =============================================================================
[BITS 16]

boot_drive_saved:   db 0        ; Will be set by Stage 1 before jump

msg_stage2:         db 'GemOS Stage 2, revision ', LOADER_REVISION_TEXT, 0x0D, 0x0A, 0
msg_a20:            db '  A20: ', 0
msg_a20_was_on:     db 'already on', 0x0D, 0x0A, 0
msg_a20_bios:       db 'on, by the BIOS', 0x0D, 0x0A, 0
msg_a20_keyboard:   db 'on, by the keyboard controller', 0x0D, 0x0A, 0
msg_a20_fast:       db 'on, by port 92h', 0x0D, 0x0A, 0
msg_memmap:         db '  Memory map: ', 0
msg_kernel:         db '  Kernel: ', 0
msg_video:          db '  Video mode: ', 0
msg_dot:            db '.', 0
msg_ok:             db 'OK', 0x0D, 0x0A, 0
msg_failed:         db 'FAILED!', 0x0D, 0x0A, 0
msg_bad_header:     db 'not a GemOS kernel!', 0x0D, 0x0A, 0

e820_left:          dw 0        ; calls left (get_memory_map)

; disk access state (disk_init)
cd_spec:            times 0x13 db 0 ; El Torito specification packet
disk_use_lba:       db 0
read_count:         dw 0        ; blocks of the read in progress
disk_spt:           dw 0
disk_heads:         dw 0

; kernel load progress
%ifdef ELTORITO_CD
cd_kernel_lba:      dd 0
%endif
load_lba:           dd 0
load_dest:          dd 0
load_left:          dw 0
load_chunk:         dw 0

; Disk Address Packet for AH=42h
align 4
dap:                db 0x10, 0
dap_count:          dw 0
dap_offset:         dw 0
dap_segment:        dw 0
dap_lba:            dq 0

; Video modes to try, best first (32 bpp with a linear framebuffer). The
; kernel scales the UI 2x on 1920x1080 and 1x on the smaller ones.
vbe_preferred:
    dw 1920, 1080
    dw 1680, 1050
    dw 1600, 900
    dw 1440, 900
    dw 1366, 768
    dw 1280, 1024
    dw 1280, 800
    dw 1280, 720
    dw 1024, 768
    dw 800, 600
vbe_preferred_end:
VBE_PREFERRED_COUNT equ ($ - vbe_preferred) / 4

; Red, green, blue: mask size and position (ModeInfoBlock offsets 31-36)
vbe_layout_32:      db 8, 16, 8, 8, 8, 0
vbe_layout_24:      db 8, 16, 8, 8, 8, 0
vbe_layout_16:      db 5, 11, 6, 5, 5, 0

vbe_list_seg:       dw 0
vbe_best_mode:      dw 0
vbe_best_rank:      db 0

; Align to 16 bytes for VBE structures
align 16
vbe_info:           times 512 db 0
vbe_mode_info:      times 256 db 0

; -----------------------------------------------------------------------------
; Boot info block for the kernel (boot_info_t, kernel/include/boot_info.h)
; -----------------------------------------------------------------------------
BOOT_INFO_MAGIC     equ 0x424D4547  ; "GEMB"
BOOT_INFO_E820_MAX  equ 32

align 16
boot_info:
bi_magic:           dd BOOT_INFO_MAGIC
bi_version:         dd 1
bi_boot_drive:      dd 0            ; BIOS drive number
bi_kernel_bytes:    dd 0            ; bytes copied to 1 MB
bi_vbe_mode:        dd 0            ; VBE mode number that was set
bi_e820_count:      dd 0
bi_e820:            times BOOT_INFO_E820_MAX * 24 db 0
bi_vbe_mode_info:   times 256 db 0  ; ModeInfoBlock of bi_vbe_mode
bi_font_8x16:       dd 0            ; VGA BIOS 8x16 font (linear), 0 = none
bi_boot_cd:         dd 0            ; 1: emulated floppy, 2: no-emulation CD
bi_loader_revision: dd LOADER_REVISION
bi_loader_lba:      dd 0            ; the sector of this loader, 0: a CD
bi_a20_method:      dd 0            ; the row of a20_ways that worked, from 1

; Pad Stage 2 to fill allocated sectors
times (STAGE2_SECTORS * 512) - ($ - $$) db 0
