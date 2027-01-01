# The GemOS 2.0 interface

The reference look is [the mock-ups accepted by the author](design/README.md). This document says how the code draws it and where to change what.

## The desktop

- **The dock** at the bottom: the gem opens Start, and next to it stand Files, Editor, Terminal, Rich Text (when installed), Paint, Photos, Tasks and Settings, then other running programs. A dash under a sign is the window in front, a dot a window behind.
- **Start** opens with the gem or Ctrl+Esc. Just type: it searches programs, packages, recent files and the commands Restart and Shut down, whether or not you type the Polish letters ("zdj" finds Zdjęcia).
- **The clock** in the corner opens Settings.
- **Settings** have the colour, brightness and wallpaper, date and time, language, this computer, and about the system. The choices are in `/System.cfg` (`stone=`, `dark=`, `lang=`) and work at once in every program.

## How the picture is made

| What | Where |
|---|---|
| Colours | names `0xFE0000nn` from `kernel/ui/theme.h`; `kernel/ui/palette.c` computes the values from the chosen stone and brightness. A program sends the name, so a change of colour is one new frame |
| Letters | `assets/ui.gfb`: Hanken Grotesk and JetBrains Mono baked on the host by `docs/design/bake_ui.py`, separately for scales 1 and 2. The kernel has no font engine and no floating point |
| Signs | outlines from `docs/design/signs.js`, rasterized on first use (`kernel/gfx/icons.c`) |
| Shadows and corners | `kernel/ui/round.c` |
| Controls | `kernel/ui/kit.c`: button, field, row, segments, switch, slider, progress and others. The kernel itself highlights what the mouse is over |
| Texts | in the code in English, marked `T("…")` in C and `t!("…")` in Rust. The Polish is in `assets/words.tsv`; `make` fails when something is missing there |

A program lays out its window itself and sends a list of drawing commands (`include/gemos/window_abi.h`). `userland/common/ui.h` helps in C, `gemos::window::Frame` in Rust, and the kernel's programs use `apps/system/zones.h`.

## Windows and questions

- A window with the flag `GEMOS_WINDOW_UNIFIED` draws its own bar, 40 px high; the last 94 px belong to the system's buttons (121 px when the window has a menu of commands).
- The kernel shows questions, Open and Save as (`include/gemos/sheet_abi.h`, `kernel/gui/sheet.c`). The program gets `GEMOS_WINDOW_ANSWER`. Keys: Enter is the first button, Esc cancels, N is "Don't save".
- One text clipboard for the whole system (`SYS_clipboard_put`, `SYS_clipboard_get`, up to 128 KB).
- A program that draws its own pixels asks for a colour with `SYS_color` and gets `GEMOS_WINDOW_COLORS` when the colours change.

Programs built for 1.1 still work: they get an ordinary window bar and keep their old colours and layout.

## Changes since 1.1

- Date and time, the wallpaper and the hardware information are in Settings.
- Paint has a fixed palette of twelve colours, and the right button picks a colour from the picture; a colour code cannot be typed.
- Settings no longer list the PCI devices; the log has their number.
- Tasks do not show the state of a process.
