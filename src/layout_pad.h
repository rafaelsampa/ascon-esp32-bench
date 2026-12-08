#ifndef LAYOUT_PAD_H
#define LAYOUT_PAD_H

#ifndef LAYOUT_PAD
#define LAYOUT_PAD 0
#endif

#if LAYOUT_PAD > 0
#define LAYOUT_STR2(x) #x
#define LAYOUT_STR(x) LAYOUT_STR2(x)
__asm__(".pushsection .text, \"ax\"\n"
        ".global ascon_layout_pad\n"
        ".align 4\n"
        "ascon_layout_pad:\n"
        ".space " LAYOUT_STR(LAYOUT_PAD) "\n"
        ".popsection\n");
#endif

#endif
