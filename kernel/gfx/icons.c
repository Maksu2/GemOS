/*
 * GemOS icons: 32x32 ARGB pixels (0xAARRGGBB), declared in icons.h.
 *
 * Each icon names its colours right above its data; one source line is
 * one row of pixels.
 */

#include "icons.h"

/* Terminal - green terminal with a >_ prompt */
#define _ 0x00000000 /* Transparent */
#define G 0xFF40C040 /* Green */
#define D 0xFF1A1A1A /* Dark */
static const uint32_t icon_terminal_data[32 * 32] = {
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,_,_,_,_,
    _,_,_,_,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,G,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,G,G,G,G,G,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,D,G,_,_,_,_,
    _,_,_,_,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,_,_,_,_,
    _,_,_,_,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,G,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
};
#undef _
#undef G
#undef D
const icon_t icon_terminal = {32, 32, icon_terminal_data};

/* About GemOS - teal diamond with a white G (GemOS logo) */
#define _ 0x00000000 /* Transparent */
#define T 0xFF00B5AD /* Teal - main */
#define W 0xFFFFFFFF /* White */
#define D 0xFF008A84 /* Teal dark */
static const uint32_t icon_about_data[32 * 32] = {
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,T,T,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,T,T,T,T,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,T,T,T,T,T,T,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,T,T,T,T,T,T,T,T,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,T,T,T,T,T,T,T,T,T,T,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,T,T,T,T,T,T,T,T,T,T,T,T,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,T,T,T,T,W,W,W,W,W,W,T,T,T,T,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,T,T,T,T,W,W,W,W,W,W,W,W,T,T,T,T,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,T,T,T,T,W,W,T,T,T,T,T,T,W,W,T,T,T,T,_,_,_,_,_,_,_,
    _,_,_,_,_,_,T,T,T,T,W,W,T,T,T,T,T,T,T,T,W,W,T,T,T,T,_,_,_,_,_,_,
    _,_,_,_,_,T,T,T,T,W,W,T,T,T,T,T,T,T,T,T,T,W,W,T,T,T,T,_,_,_,_,_,
    _,_,_,_,T,T,T,T,W,W,T,T,T,T,T,T,T,T,T,T,T,T,W,W,T,T,T,T,_,_,_,_,
    _,_,_,T,T,T,T,W,W,T,T,T,T,T,W,W,W,W,W,W,T,T,T,W,W,T,T,T,T,_,_,_,
    _,_,_,T,T,T,T,W,W,T,T,T,T,T,W,W,W,W,W,W,T,T,T,W,W,T,T,T,T,_,_,_,
    _,_,_,_,D,D,D,D,W,W,D,D,D,D,D,D,D,D,D,D,D,D,W,W,D,D,D,D,_,_,_,_,
    _,_,_,_,_,D,D,D,D,W,W,D,D,D,D,D,D,D,D,D,D,W,W,D,D,D,D,_,_,_,_,_,
    _,_,_,_,_,_,D,D,D,D,W,W,D,D,D,D,D,D,D,D,W,W,D,D,D,D,_,_,_,_,_,_,
    _,_,_,_,_,_,_,D,D,D,D,W,W,D,D,D,D,D,D,W,W,D,D,D,D,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,D,D,D,D,W,W,W,W,W,W,W,W,D,D,D,D,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,D,D,D,D,W,W,W,W,W,W,D,D,D,D,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,D,D,D,D,D,D,D,D,D,D,D,D,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,D,D,D,D,D,D,D,D,D,D,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,D,D,D,D,D,D,D,D,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,D,D,D,D,D,D,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,D,D,D,D,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,D,D,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
};
#undef _
#undef T
#undef W
#undef D
const icon_t icon_about = {32, 32, icon_about_data};

/* Text editor - white page with blue text lines */
#define _ 0x00000000 /* Transparent */
#define O 0xFF606060 /* Gray - outline */
#define W 0xFFFFFFFF /* White - page */
#define B 0xFF4080C0 /* Blue - text lines */
static const uint32_t icon_textedit_data[32 * 32] = {
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,B,B,B,B,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,B,B,B,B,B,B,B,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,B,B,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,B,B,B,B,B,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,B,B,B,B,B,B,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,B,B,B,B,B,B,B,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,W,O,_,_,_,_,_,_,
    _,_,_,_,_,_,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,O,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
    _,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,_,
};
#undef _
#undef O
#undef W
#undef B
const icon_t icon_textedit = {32, 32, icon_textedit_data};

/* Missing icon - red square (dock fallback) */
#define R 0xFFFF4040 /* Red */
static const uint32_t icon_missing_data[32 * 32] = {
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
    R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,R,
};
#undef R
const icon_t icon_missing = {32, 32, icon_missing_data};

/* Folder - gold folder with a shadow (file explorer) */
#define _T 0x00000000 /* Transparent */
#define F4 0xFFCC7700 /* Tab dark */
#define F3 0xFFF0C050 /* Gold highlight */
#define F1 0xFFE8A020 /* Gold main */
#define F2 0xFFD08810 /* Gold shadow */
static const uint32_t icon_folder_data[32 * 32] = {
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,F4,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F4,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F3,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F1,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F4,_T,_T,_T,_T,
    _T,_T,_T,F4,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F2,F4,_T,_T,_T,_T,
    _T,_T,_T,_T,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,F4,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
};
#undef _T
#undef F4
#undef F3
#undef F1
#undef F2
const icon_t icon_folder = {32, 32, icon_folder_data};

/* Text file - white page with blue lines and a folded corner (file explorer) */
#define _T 0x00000000 /* Transparent */
#define PB 0xFFDDDDDD /* Page border/shadow */
#define PG 0xFFF0F0F0 /* Page white */
#define FL 0xFFD0D0D0 /* Fold color */
#define LN 0xFF4488CC /* Line color (blue) */
static const uint32_t icon_textfile_data[32 * 32] = {
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,LN,LN,LN,LN,LN,LN,LN,LN,LN,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,LN,LN,LN,LN,LN,LN,LN,LN,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,LN,LN,LN,LN,LN,LN,LN,LN,LN,LN,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
};
#undef _T
#undef PB
#undef PG
#undef FL
#undef LN
const icon_t icon_textfile = {32, 32, icon_textfile_data};

/* Generic file - white page with a gray folded corner (file explorer) */
#define _T 0x00000000 /* Transparent */
#define PB 0xFFBBBBBB /* Page border */
#define PG 0xFFE8E8E8 /* Page gray-white */
#define FL 0xFFA0A0A0 /* Fold color */
static const uint32_t icon_generic_data[32 * 32] = {
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,FL,FL,FL,FL,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PG,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,PB,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
    _T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,_T,
};
#undef _T
#undef PB
#undef PG
#undef FL
const icon_t icon_generic_file = {32, 32, icon_generic_data};

const icon_t icon_versions = {0, 0, 0};
const icon_t icon_package = {0, 0, 0};
const icon_t icon_floppy = {0, 0, 0};
const icon_t icon_system = {0, 0, 0};
const icon_t icon_setup = {0, 0, 0};
const icon_t icon_disk = {0, 0, 0};
const icon_t icon_cd = {0, 0, 0};
const icon_t icon_paint = {0, 0, 0};
const icon_t icon_usb = {0, 0, 0};

/* A hard disk seen from the front: case, a slot and the activity light */
static void outline_disk(gfx_context_t *ctx, int x, int y, int top,
                         uint32_t ink) {
  gfx_draw_rect(ctx, x + 1, y + top, 14, 15 - top, ink);
  gfx_draw_line(ctx, x + 3, y + top + (15 - top) / 2, x + 8,
                y + top + (15 - top) / 2, ink);
  gfx_fill_rect(ctx, x + 11, y + top + (15 - top) / 2, 2, 1, ink);
}

/* A parcel: lid and box, tied with a band down the middle */
static void outline_parcel(gfx_context_t *ctx, int x, int y, int top,
                           uint32_t ink) {
  gfx_draw_rect(ctx, x + 1, y + top, 14, 3, ink);
  gfx_draw_rect(ctx, x + 2, y + top + 2, 12, 14 - top - 1, ink);
  gfx_draw_line(ctx, x + 8, y + top, x + 8, y + 14, ink);
}

void icon_draw_outline(gfx_context_t *ctx, int x, int y, const icon_t *icon,
                       uint32_t ink) {
  if (icon == &icon_disk) {
    outline_disk(ctx, x, y, 4, ink);
  } else if (icon == &icon_paint) {
    gfx_draw_rect(ctx, x + 1, y + 2, 14, 11, ink);
    gfx_draw_line(ctx, x + 3, y + 10, x + 6, y + 7, ink);
    gfx_draw_line(ctx, x + 6, y + 7, x + 8, y + 9, ink);
    gfx_draw_line(ctx, x + 8, y + 9, x + 12, y + 5, ink);
    gfx_fill_rect(ctx, x + 4, y + 4, 2, 2, ink);
  } else if (icon == &icon_usb) {
    /* a stick standing up: the plug with its two holes, then the body */
    gfx_draw_rect(ctx, x + 5, y + 1, 6, 4, ink);
    gfx_fill_rect(ctx, x + 6, y + 2, 1, 1, ink);
    gfx_fill_rect(ctx, x + 9, y + 2, 1, 1, ink);
    gfx_draw_rect(ctx, x + 3, y + 5, 10, 10, ink);
    gfx_draw_line(ctx, x + 6, y + 9, x + 9, y + 9, ink);
  } else if (icon == &icon_cd) {
    /* a disc: the rim as an octagon, the hole in the middle */
    gfx_draw_line(ctx, x + 5, y + 1, x + 10, y + 1, ink);
    gfx_draw_line(ctx, x + 10, y + 1, x + 14, y + 5, ink);
    gfx_draw_line(ctx, x + 14, y + 5, x + 14, y + 10, ink);
    gfx_draw_line(ctx, x + 14, y + 10, x + 10, y + 14, ink);
    gfx_draw_line(ctx, x + 10, y + 14, x + 5, y + 14, ink);
    gfx_draw_line(ctx, x + 5, y + 14, x + 1, y + 10, ink);
    gfx_draw_line(ctx, x + 1, y + 10, x + 1, y + 5, ink);
    gfx_draw_line(ctx, x + 1, y + 5, x + 5, y + 1, ink);
    gfx_draw_rect(ctx, x + 6, y + 6, 4, 4, ink);
  } else if (icon == &icon_setup) {
    /* an arrow going down into a disk */
    gfx_draw_line(ctx, x + 8, y + 1, x + 8, y + 7, ink);
    gfx_draw_line(ctx, x + 8, y + 7, x + 5, y + 4, ink);
    gfx_draw_line(ctx, x + 8, y + 7, x + 11, y + 4, ink);
    outline_disk(ctx, x, y, 9, ink);
  } else if (icon == &icon_package) {
    outline_parcel(ctx, x, y, 4, ink);
  } else if (icon == &icon_versions) {
    /* an arrow rising out of an open parcel: two flaps, walls, floor */
    gfx_draw_line(ctx, x + 8, y + 1, x + 8, y + 11, ink);
    gfx_draw_line(ctx, x + 8, y + 1, x + 5, y + 4, ink);
    gfx_draw_line(ctx, x + 8, y + 1, x + 11, y + 4, ink);
    gfx_draw_line(ctx, x + 1, y + 8, x + 5, y + 8, ink);
    gfx_draw_line(ctx, x + 11, y + 8, x + 15, y + 8, ink);
    gfx_draw_line(ctx, x + 2, y + 8, x + 2, y + 14, ink);
    gfx_draw_line(ctx, x + 14, y + 8, x + 14, y + 14, ink);
    gfx_draw_line(ctx, x + 2, y + 14, x + 14, y + 14, ink);
  } else if (icon == &icon_floppy) {
    /* body with a cut corner, the metal shutter and the label */
    gfx_draw_line(ctx, x + 2, y + 1, x + 12, y + 1, ink);
    gfx_draw_line(ctx, x + 12, y + 1, x + 14, y + 3, ink);
    gfx_draw_line(ctx, x + 14, y + 3, x + 14, y + 14, ink);
    gfx_draw_line(ctx, x + 14, y + 14, x + 2, y + 14, ink);
    gfx_draw_line(ctx, x + 2, y + 14, x + 2, y + 1, ink);
    gfx_draw_rect(ctx, x + 5, y + 1, 6, 4, ink);
    gfx_draw_line(ctx, x + 9, y + 2, x + 9, y + 3, ink);
    gfx_draw_rect(ctx, x + 4, y + 8, 8, 6, ink);
  } else if (icon == &icon_system) {
    /* a cut gem: table, girdle and the point below */
    gfx_draw_line(ctx, x + 4, y + 2, x + 12, y + 2, ink);
    gfx_draw_line(ctx, x + 12, y + 2, x + 15, y + 6, ink);
    gfx_draw_line(ctx, x + 15, y + 6, x + 8, y + 14, ink);
    gfx_draw_line(ctx, x + 8, y + 14, x + 1, y + 6, ink);
    gfx_draw_line(ctx, x + 1, y + 6, x + 4, y + 2, ink);
    gfx_draw_line(ctx, x + 1, y + 6, x + 15, y + 6, ink);
    gfx_draw_line(ctx, x + 6, y + 2, x + 5, y + 6, ink);
    gfx_draw_line(ctx, x + 10, y + 2, x + 11, y + 6, ink);
    gfx_draw_line(ctx, x + 5, y + 6, x + 8, y + 14, ink);
    gfx_draw_line(ctx, x + 11, y + 6, x + 8, y + 14, ink);
  } else if (icon == &icon_folder) {
    gfx_draw_rect(ctx, x + 1, y + 4, 14, 11, ink);
    gfx_draw_line(ctx, x + 2, y + 2, x + 6, y + 2, ink);
    gfx_draw_line(ctx, x + 1, y + 3, x + 1, y + 4, ink);
    gfx_draw_line(ctx, x + 6, y + 2, x + 8, y + 4, ink);
  } else if (icon == &icon_terminal) {
    gfx_draw_rect(ctx, x + 1, y + 2, 14, 12, ink);
    gfx_draw_line(ctx, x + 4, y + 5, x + 7, y + 8, ink);
    gfx_draw_line(ctx, x + 7, y + 8, x + 4, y + 11, ink);
    gfx_draw_line(ctx, x + 9, y + 11, x + 12, y + 11, ink);
  } else if (icon == &icon_about) {
    gfx_draw_rect(ctx, x + 2, y + 2, 12, 12, ink);
    gfx_put_pixel(ctx, x + 8, y + 5, ink);
    gfx_draw_line(ctx, x + 8, y + 7, x + 8, y + 11, ink);
  } else if (icon == &icon_generic_file || icon == &icon_textfile ||
             icon == &icon_textedit) {
    gfx_draw_rect(ctx, x + 3, y + 1, 10, 14, ink);
    if (icon != &icon_generic_file) {
      gfx_draw_line(ctx, x + 5, y + 6, x + 10, y + 6, ink);
      gfx_draw_line(ctx, x + 5, y + 9, x + 10, y + 9, ink);
      gfx_draw_line(ctx, x + 5, y + 12, x + 8, y + 12, ink);
    }
  } else {
    gfx_draw_rect(ctx, x + 1, y + 2, 14, 12, ink);
    gfx_draw_line(ctx, x + 1, y + 5, x + 14, y + 5, ink);
  }
}
