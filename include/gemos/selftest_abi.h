#ifndef GEMOS_SELFTEST_ABI_H
#define GEMOS_SELFTEST_ABI_H

/*
 * Self-test image only (make selftest): kernel/selftest.c and the test
 * programs in userland/selftest/ agree on these values. Macros only, so
 * the assembly programs can include this file too.
 *
 * A test program's image contains GEMOS_SELFTEST_MARKER followed by a
 * 32-bit test number; the kernel writes the number before it starts the
 * program.
 */
#define GEMOS_SELFTEST_MARKER "GEMOSTESTARG"
#define GEMOS_SELFTEST_MARKER_SIZE 12

/* Ring 3 data segment that is marked not present (kernel/gdt.c, self-test
 * builds): loading it into DS raises #NP, into SS #SS. */
#define GEMOS_SELFTEST_NP_SELECTOR 0x3B

/* FAULTS.ELF: raises one exception per test number. It exits with
 * GEMOS_SELFTEST_SURVIVED if the exception did not come. */
#define GEMOS_FAULT_DIVIDE 0          /* #DE div by zero */
#define GEMOS_FAULT_DEBUG 1           /* #DB single step (EFLAGS.TF) */
#define GEMOS_FAULT_BREAKPOINT 2      /* #BP int3 */
#define GEMOS_FAULT_OVERFLOW 3        /* #OF into */
#define GEMOS_FAULT_BOUND 4           /* #BR bound */
#define GEMOS_FAULT_INVALID_OPCODE 5  /* #UD ud2 */
#define GEMOS_FAULT_INVALID_TSS 6     /* #TS iret with EFLAGS.NT */
#define GEMOS_FAULT_NOT_PRESENT 7     /* #NP DS <- not-present segment */
#define GEMOS_FAULT_STACK_SEGMENT 8   /* #SS SS <- not-present segment */
#define GEMOS_FAULT_GP_PRIVILEGED 9   /* #GP cli */
#define GEMOS_FAULT_GP_KERNEL_GATE 10 /* #GP int 0x81 (kernel-only gate) */
#define GEMOS_FAULT_PF_CODE_WRITE 11  /* #PF write to the program's code */
#define GEMOS_FAULT_PF_KERNEL_READ 12 /* #PF read kernel memory */
#define GEMOS_FAULT_PF_KERNEL_JUMP 13 /* #PF call into kernel code */
#define GEMOS_FAULT_PF_STACK 14       /* #PF run off the user stack */
#define GEMOS_FAULT_X87 15            /* #MF unmasked x87 divide by zero */
#define GEMOS_FAULT_SIMD 16           /* #XM unmasked SSE divide by zero */
#define GEMOS_FAULT_COUNT 17
#define GEMOS_SELFTEST_SURVIVED 99
/* The CPU flagged the exception but did not raise it (QEMU's TCG does not
 * raise #XM, for one). */
#define GEMOS_SELFTEST_NOT_RAISED 98

/* FPUCHECK.ELF: test number 1 or 2 selects one of two sets of x87 and SSE
 * register values, which the program keeps checking for
 * GEMOS_FPUCHECK_MS milliseconds while it gives up the CPU; 0 exits at
 * once. Exit codes: */
#define GEMOS_FPUCHECK_OK 0
#define GEMOS_FPUCHECK_X87_CHANGED 1
#define GEMOS_FPUCHECK_SSE_CHANGED 2
#define GEMOS_FPUCHECK_BAD_ARGUMENT 3
#define GEMOS_FPUCHECK_MS 3000

/* FILETEST.ELF: the file syscalls from Ring 3. The kernel starts it as
 * GEMOS_FILETEST_PATH with GEMOS_FILETEST_BIG as its argument, which it
 * checks in argv first. Its image holds a table of
 * GEMOS_FILETEST_SIZE bytes (byte i is GEMOS_FILETEST_BYTE(i)), so it is
 * larger than 64 KB and also tests the loader. It checks the table, writes
 * it to GEMOS_FILETEST_BIG and reads it back, writes a small file in
 * GEMOS_FILETEST_SUBDIR (the kernel creates the directories), then tries
 * to change programs. Exit code: 0, or the first step that failed. */
#define GEMOS_FILETEST_PATH "/fstest/FILETEST.ELF"
#define GEMOS_FILETEST_SIZE 81920
#define GEMOS_FILETEST_BYTE(i) (((((i) >> 8) ^ (((i) * 13) + 5))) & 0xFF)
#define GEMOS_FILETEST_BIG "/fstest/big.bin"
#define GEMOS_FILETEST_SUBDIR "/fstest/sub/deeper"
#define GEMOS_FILETEST_NOTE "/fstest/sub/deeper/note.txt"
#define GEMOS_FILETEST_NOTE_TEXT "Written by FILETEST.ELF through SYS_file_write.\n"
#define GEMOS_FILETEST_OK 0
#define GEMOS_FILETEST_IMAGE 1        /* the table in the image is wrong */
#define GEMOS_FILETEST_WRITE 2        /* writing GEMOS_FILETEST_BIG failed */
#define GEMOS_FILETEST_READ 3         /* reading it back failed or differed */
#define GEMOS_FILETEST_NOTE_FAILED 4  /* GEMOS_FILETEST_NOTE failed */
#define GEMOS_FILETEST_READ_PROGRAM 5 /* reading UTERM.ELF failed */
#define GEMOS_FILETEST_OVERWRITE 6    /* overwriting UTERM.ELF was allowed */
#define GEMOS_FILETEST_OTHER_CASE 7   /* creating uterm.elf was allowed */
#define GEMOS_FILETEST_SLASH 8        /* writing "UTERM.ELF/" was allowed */
#define GEMOS_FILETEST_NEW_PROGRAM 9  /* creating /fstest/NEW.ELF was allowed */
#define GEMOS_FILETEST_NO_DIR 10      /* a write into a missing directory did
                                         not return GEMOS_ERR_NOENT */
#define GEMOS_FILETEST_ARGS 11        /* argc or argv were not as started */
#define GEMOS_FILETEST_RENAME_PROGRAM 12 /* a rename to or from *.ELF was allowed */
#define GEMOS_FILETEST_COPY_DELETE 13 /* SYS_entry_copy or SYS_entry_delete failed */

/* LONGIO.ELF: long file syscalls. The kernel slows down every sector it
 * writes while LONGIO.ELF runs, so a write of GEMOS_LONGIO_SIZE bytes
 * takes about half a second. Its files hold one pattern each: byte i of
 * pattern p is GEMOS_LONGIO_BYTE(i, p), and byte 0 tells the patterns
 * 1..GEMOS_LONGIO_PATTERNS apart. The test number says what it does: */
#define GEMOS_LONGIO_TIMED 1  /* write pattern 1 to FILE_A; the exit code
                                 is how many ms the syscall took, -1 if it
                                 failed */
#define GEMOS_LONGIO_WRITER 2 /* write patterns 2, 3, 4 and 5 to FILE_A */
#define GEMOS_LONGIO_READER 3 /* read FILE_A GEMOS_LONGIO_READS times */
#define GEMOS_LONGIO_OTHER 4  /* write pattern 6 to FILE_B, read it back */
#define GEMOS_LONGIO_VICTIM 5 /* write pattern 8 to FILE_C; the kernel
                                 kills it half way */
#define GEMOS_LONGIO_DIR "/longio"
#define GEMOS_LONGIO_FILE_A "/longio/a.bin"
#define GEMOS_LONGIO_FILE_B "/longio/b.bin"
#define GEMOS_LONGIO_FILE_C "/longio/c.bin"
#define GEMOS_LONGIO_SIZE (128 * 1024)
#define GEMOS_LONGIO_PATTERNS 8
#define GEMOS_LONGIO_BYTE(i, p) \
  (((uint32_t)(i) * 7U + ((uint32_t)(i) >> 9) + (uint32_t)(p) * 61U) & 0xFFU)
#define GEMOS_LONGIO_READS 6
/* Exit codes of the other tests: */
#define GEMOS_LONGIO_OK 0
#define GEMOS_LONGIO_BAD_TEST 1    /* unknown test number */
#define GEMOS_LONGIO_WRITE 2       /* a write failed */
#define GEMOS_LONGIO_READ 3        /* a read failed or had the wrong size */
#define GEMOS_LONGIO_TORN 4        /* a read was not one whole pattern */
#define GEMOS_LONGIO_WRONG 5       /* read back another pattern */
#define GEMOS_LONGIO_SURVIVED 6    /* VICTIM: the write returned */

/* MEMTEST.ELF: the heap (SYS_memory) and malloc. It logs
 * "[MEMTEST] Took N MB" when it has taken all the RAM it could get, and
 * exits with one of these: */
#define GEMOS_MEMTEST_OK 0
#define GEMOS_MEMTEST_QUERY 1     /* SYS_memory's info was wrong */
#define GEMOS_MEMTEST_DIRECT 2    /* growing or shrinking the heap failed */
#define GEMOS_MEMTEST_LIMIT 3     /* a size above the limit was accepted */
#define GEMOS_MEMTEST_SMALL 4     /* small blocks lost their contents */
#define GEMOS_MEMTEST_REALLOC 5   /* realloc lost the contents */
#define GEMOS_MEMTEST_ALIGNED 6   /* aligned_alloc gave a wrong address */
#define GEMOS_MEMTEST_CALLOC 7    /* calloc gave memory that was not zero */
#define GEMOS_MEMTEST_ALL_RAM 8   /* the big blocks lost their contents */
#define GEMOS_MEMTEST_GIVE_BACK 9 /* freed memory did not go back */
#define GEMOS_MEMTEST_STEPS 10

#endif /* GEMOS_SELFTEST_ABI_H */
