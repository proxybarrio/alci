/* Contiki CTK on ELKS: keyboard codes (prototype) */
#ifndef __CTK_ARCH_H__
#define __CTK_ARCH_H__
#include <ctype.h>
typedef unsigned char ctk_arch_key_t;
unsigned char ctk_arch_keyavail(void);
ctk_arch_key_t ctk_arch_getkey(void);
ctk_arch_key_t ctk_arch_peekkey(void);   /* the next key, left there (0: none) */
#define CH_CURS_UP    0x80
#define CH_CURS_DOWN  0x81
#define CH_CURS_LEFT  0x82
#define CH_CURS_RIGHT 0x83
#define CH_F1         0x84
#define CH_F2         0x85
#define CH_F3         0x86
#define CH_F4         0x87
#define CH_F5         0x88
#define CH_HOME       0x89
#define CH_END        0x8a
#define CH_PGUP       0x8b
#define CH_PGDN       0x8c
#define CH_DELFWD     0x8d      /* Delete (CH_DEL is Backspace) */
#define CH_CLOSEWIN   0x8e      /* Alt-F4: close the window in front */
#define CH_ALTTAB     0x8f      /* Alt-Tab: the next window in the switcher */
#define CH_ALTTAB_BACK 0x90     /* Shift-Alt-Tab: the one before */
#define CH_ALTUP      0x91      /* Alt let go after Alt-Tab */
#define CH_ALTESC     0x92      /* Alt-Esc: the window in front to the back */
#define CH_ALTSPACE   0x93      /* Alt-Space: the menu of the window */
#define CH_SHIFT_UP    0x94     /* Shift and an arrow, Home, End: selecting */
#define CH_SHIFT_DOWN  0x95
#define CH_SHIFT_LEFT  0x96
#define CH_SHIFT_RIGHT 0x97
#define CH_SHIFT_HOME  0x98
#define CH_SHIFT_END   0x99
#define CH_F7          0x9a     /* F6 is the keyboard pointer (main.c) */
#define CH_F8          0x9b
#define CH_F9          0x9c
#define CH_F10         0x9d
#define CH_ENTER      '\r'
#define CH_TAB        '\t'
#define CH_DEL        0x08
#define CH_ESC        0x1b
#define ctk_arch_isprint(x) isprint(x)
#endif
