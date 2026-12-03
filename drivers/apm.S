/* BIOS APM via INT 15h. This blob runs from the old stage-2 disk buffer
 * (physical 0x20000..0x27fff); no change to the on-disk bootstrap. Called
 * only on the final shutdown path with IRQs and NMIs masked. */
.set BASE, 0x20000
.set SEG, BASE >> 4
.set RM_STACK, 0x7ff0
.set KCODE, 0x08
.set KDATA, 0x10
.set CODE16, 0x18
.set DATA16, 0x20
#define OFF(label) (label - apm_thunk_start)
#define PHYS(label) (BASE + OFF(label))

.section .rodata.apm,"a",@progbits
.global apm_thunk_start, apm_thunk_end
.code32
apm_thunk_start:
    pushal
    movl %esp, PHYS(saved_esp)
    sgdt PHYS(saved_gdt)
    sidt PHYS(saved_idt)
    movl %cr0, %eax
    movl %eax, PHYS(saved_cr0)
    andl $0x7fffffff, %eax
    movl %eax, %cr0
    lgdt PHYS(temporary_gdt)
    ljmp $CODE16, $OFF(pm16)

.code16
pm16:
    movw $DATA16, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    movw $RM_STACK, %sp
    lidtl OFF(real_idt)
    movl %cr0, %eax
    andl $0xfffffffe, %eax
    movl %eax, %cr0
    ljmp $SEG, $OFF(real_mode)

real_mode:
    movw $SEG, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    xorw %bx, %bx
    movw $0x5300, %ax         /* Installation check */
    int $0x15
    jc no_apm
    cmpw $0x504d, %bx         /* 'PM' */
    jne no_apm
    xorw %bx, %bx
    movw $0x5304, %ax         /* Disconnect any existing connection */
    int $0x15
    xorw %bx, %bx
    movw $0x5301, %ax         /* Connect real-mode interface */
    int $0x15
    jc failed
    xorw %bx, %bx
    movw $0x0101, %cx
    movw $0x530e, %ax         /* Negotiate 1.1 where supported */
    int $0x15
    movw $1, %bx
    movw $1, %cx
    movw $0x5308, %ax         /* Enable power management */
    int $0x15
    movw $1, %bx
    movw $3, %cx
    movw $0x5307, %ax         /* Set all devices to Off */
    int $0x15
failed:
    movb $1, %cs:OFF(result)
    jmp return_pm
no_apm:
    movb $0, %cs:OFF(result)
return_pm:
    cli
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmpl $KCODE, $PHYS(pm32)

.code32
pm32:
    movw $KDATA, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    movl PHYS(saved_cr0), %eax
    movl %eax, %cr0
    lgdt PHYS(saved_gdt)
    lidt PHYS(saved_idt)
    movl PHYS(saved_esp), %esp
    popal
    movzbl PHYS(result), %eax
    cld
    ret

.balign 8
thunk_gdt:
    .quad 0
    .quad 0x00cf9a000000ffff    /* flat 32-bit code and data */
    .quad 0x00cf92000000ffff
    .quad 0x00009a020000ffff    /* 16-bit, base = 0x20000 */
    .quad 0x000092020000ffff
thunk_gdt_end:
temporary_gdt:
    .word thunk_gdt_end - thunk_gdt - 1
    .long PHYS(thunk_gdt)
real_idt:
    .word 0x3ff
    .long 0
saved_gdt: .space 6
saved_idt: .space 6
saved_cr0: .long 0
saved_esp: .long 0
result: .byte 0
apm_thunk_end:

.section .note.GNU-stack,"",@progbits
