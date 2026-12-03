; El Torito no-emulation bootstrap. BIOS loads one 2048-byte CD block
; at 0000:7c00. mkiso fills the Boot Information Table at offset 8.
; Only the first 512 bytes are live when the CD variant of Stage 2 is
; read at 0000:7e00. The next eight CD blocks contain that loader, and
; the kernel starts in the block after it.
[BITS 16]
[ORG 0x7c00]

    jmp 0x0000:start
times 8 - ($ - $$) db 0
    dd 0                        ; ISO primary volume descriptor LBA
boot_lba:
    dd 0                        ; first CD block of this boot image
    times 48 db 0               ; image length, checksum and reserved words

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    mov [drive], dl
    sti
    mov eax, [boot_lba]
    test eax, eax
    jz failed
    inc eax
    mov [dap_lba], eax
    mov byte [retries], 3
.retry:
    mov word [dap_count], 8
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    stc
    push ds
    int 0x13
    pop ds
    jnc .ready
    dec byte [retries]
    jnz .retry
    jmp failed
.ready:
    mov ebp, [boot_lba]
    add ebp, 9
    mov dl, [drive]
    jmp 0x0000:0x7e00

failed:
    mov si, message
.next:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0e
    xor bx, bx
    int 0x10
    jmp .next
.halt:
    cli
    hlt
    jmp .halt

align 4
dap: db 0x10, 0
dap_count: dw 8
    dw 0x7e00, 0
dap_lba: dq 0
drive: db 0
retries: db 0
message: db 'GemOS CD needs BIOS extended CD reads.', 13, 10, 0

times 510 - ($ - $$) db 0
dw 0xaa55
times 2048 - ($ - $$) db 0
