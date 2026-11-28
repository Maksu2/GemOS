# GemFS v3

On-disk format of GemFS, the file system of GemOS. `tools/mkgemfs` creates
and inspects it, `kernel/fs/gemfs.c` mounts it. All numbers are little
endian.

## Where it is

On the system disk GemOS starts from, GemFS is partition 1 (MBR type
`0x7F`, from sector 8192) behind the boot area
([PACKAGES.md](PACKAGES.md)). A disk made with `tools/mkgemfs format`
without `--boot-area` holds GemFS from sector 0, without a partition table
(a data disk next to the ISO). The kernel mounts the first ATA disk that
has either. Below, LBA counts from the start of the file system.

## Layout

The file system is made of 4096-byte blocks (8 sectors): block `n` starts
at LBA `8n`.

| Blocks | Content |
|---|---|
| 0 | superblock (the first 512 bytes; the rest of the block is zero) |
| `bitmap_start` … | allocation bitmap, `bitmap_blocks` blocks: bit `n` (byte `n / 8`, bit `n % 8`) set = block `n` in use |
| `inode_start` … | inode table, `inode_blocks` blocks of 32 inodes |
| `data_start` … `total_blocks - 1` | file and directory data |

## Superblock

| Offset | Size | Field |
|---:|---:|---|
| 0 | 8 | magic `GEMOS-FS` |
| 8 | 4 | version = 3 |
| 12 | 4 | block size = 4096 |
| 16 | 4 | `total_blocks`: size of the file system; it must fit on the disk |
| 20 | 4 | `bitmap_start` = 1 |
| 24 | 4 | `bitmap_blocks` = ⌈`total_blocks` / 32768⌉ |
| 28 | 4 | `inode_start` = `bitmap_start` + `bitmap_blocks` |
| 32 | 4 | `inode_blocks` = `inode_count` / 32 |
| 36 | 4 | `inode_count`: a multiple of 32, 64 … 8192; inode 0 is never used |
| 40 | 4 | `data_start` = `inode_start` + `inode_blocks` |
| 44 | 4 | root inode = 1 |
| 48 | 16 | label, NUL padded |
| 64 | 444 | reserved, zero |
| 508 | 4 | CRC-32 (IEEE 802.3, as `zlib.crc32`) of bytes 0–507 |

The kernel mounts a disk only if the magic, version, block size, CRC and all
layout fields are right, `total_blocks` fits on the disk (at most 2^20
blocks, 4 GiB), the bitmap marks blocks 0 … `data_start - 1` as used and
inode 1 is a directory. A disk that fails any check is never written: the
system then runs without a file system. Only `tools/mkgemfs format` writes a
superblock; the kernel never formats a disk.

## Inode (128 bytes)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 2 | type: 0 free, 1 file, 2 directory |
| 2 | 2 | flags: bit 0 = system file (a program seeded by the kernel; read-only for processes) |
| 4 | 4 | size in bytes; a directory has 4096 × its number of blocks |
| 8 | 4 | parent directory inode (the root's parent is the root) |
| 12 | 4 | version: CRC-32 of the image for seeded programs, 0 otherwise |
| 16 | 48 | `direct[12]`: block numbers of the first 12 blocks, 0 = none |
| 64 | 4 | `indirect`: a block with 1024 block numbers for blocks 12 … 1035, 0 = none |
| 68 | 60 | reserved, zero |

A file of `size` bytes has ⌈`size` / 4096⌉ blocks, in order and all listed;
the unused end of its last block is zero. The largest file has 1036 blocks,
4 243 456 bytes. Directories use the direct blocks only: at most 12 blocks of
64 entries.

## Directory entry (64 bytes)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | inode, 0 = free slot |
| 4 | 1 | type, the same as the inode's |
| 5 | 3 | reserved, zero |
| 8 | 56 | name, NUL padded: 1–55 bytes, no `/`, not `.` or `..` |

There are no `.` and `..` entries; an inode knows its parent. Every used
inode except the root has exactly one directory entry.

## Paths

Names separated by `/`, relative to the root; a leading `/` is optional.
At most 127 bytes. Names are case sensitive.

GemOS creates `/Home` on a mounted data disk if the name is free. The
Explorer displays this directory as `~` and opens there. UTEXTEDIT expands
`~/` and relative names in its file prompts to `/Home/`. Applications and
host tools can use the absolute pathname `/Home`.

## Update order

Writes are ordered so that a crash leaves at worst blocks or inodes that are
marked used but not referenced (`tools/mkgemfs check` lists them), never a
reference to a free block or inode:

- Writing a file puts the new contents into newly allocated blocks (bitmap
  first, then the data), then writes the inode (the commit), then frees the
  old blocks. A crash keeps either the old or the new contents.
- A new file or directory gets its inode written before the directory entry
  that points to it.
- A rename within a directory updates the name in the sector containing its
  directory entry. The inode and its allocated blocks stay in place. The
  kernel checks for name collisions and path length before writing.
- A copy (`gemfs_copy_user`) is a series of ordinary writes: the
  directories with `mkdir`, every file as a new file (copy-on-write, as
  above). It holds the lock from start to end. On an error the partial
  copy is deleted; a crash in the middle leaves a consistent tree with
  part of the copy, which the user can delete.
- Deleting removes the directory entry first, then frees the blocks and the
  inode. A directory is deleted with everything in it.

The kernel frees such leftovers when it mounts the disk: it walks the tree
from the root, and every block and inode marked used that the walk does not
reach is freed (inodes first, then the bitmap). It frees nothing if the
tree is not as this order leaves it: an inode, a directory or an indirect
block that cannot be read, a block pointer outside the data area, a bad
entry, an entry for a free inode, an inode in two entries, a block in two
inodes, or a block of the tree marked free. It cannot tell then what
belongs to whom, so it leaves the disk to `tools/mkgemfs check`. On a disk
with nothing to free, the mount writes nothing.
