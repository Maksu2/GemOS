Subset of upstream lwIP 2.2.1, tag STABLE-2_2_1_RELEASE,
commit 77dcd25a72509eb83f72b033d219b1d40cd8eb95.
Sources are licensed under COPYING. The port makes mem.c include stdio.h
only when lwIP memory overflow diagnostics are enabled.
GemOS configuration and platform hooks are in kernel/net/.
