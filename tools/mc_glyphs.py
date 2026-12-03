#!/usr/bin/env python3
"""Deriva i glifi multicolor dei pezzi (src/charset_mc.h) dai glifi hires
di src/charset_img.h. Ogni coppia di pixel orizzontali del glifo hires
(campo a bit 1 = color RAM, corpo a bit 0 = $D021) diventa una coppia di
bit del glifo MC, che occupa lo stesso slot del charset (glyph 64-171):

    11  campo + campo   -> 11  color RAM (colore della casa)
    00  corpo + corpo   -> 01  corpo dei bianchi ($D022), set [0]
                           10  corpo dei neri   ($D023), set [1]
    01/10  coppia mista -> 00  contorno ($D021)

Idempotente: legge i set nero (glyph 64-125) e bianco (118-171) dall'
immagine stessa, quindi rieseguire lo script dà sempre lo stesso file.

Uso: python3 tools/mc_glyphs.py
"""
import re
import sys

SRC = "src/charset_img.h"
DST = "src/charset_mc.h"
BLACK_BASE, WHITE_BASE, N = 64, 118, 54

with open(SRC) as f:
    src = f.read()

body = src.split("const unsigned char charset_img[1664] = {")[1].split("};")[0]
vals = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", body)]
if len(vals) != 1664:
    sys.exit("charset_img.h: attesi 1664 byte, trovati %d" % len(vals))


def hires_to_mc(b, white):
    """Coppie di pixel di un byte hires -> byte multicolor."""
    body_pair = 0b01 if white else 0b10
    out = 0
    for i in range(4):
        left = (b >> (7 - 2 * i)) & 1
        right = (b >> (6 - 2 * i)) & 1
        pair = (left << 1) | right
        if pair == 0b11:
            mc = 0b11            # campo: color RAM
        elif pair == 0b00:
            mc = body_pair       # corpo: $D022 bianchi / $D023 neri
        else:
            mc = 0b00            # coppia mista: contorno $D021
        out |= mc << (6 - 2 * i)
    return out


def set_glyphs(base, white):
    """[pezzo][cella][byte] per un set, cella = riga*3 + colonna."""
    return [[[hires_to_mc(vals[(base + p * 9 + c) * 8 + b], white)
              for b in range(8)]
             for c in range(9)]
            for p in range(6)]


mc = [set_glyphs(WHITE_BASE, True), set_glyphs(BLACK_BASE, False)]

lines = []
lines.append(
    "/* Glifi multicolor dei pezzi, derivati dai glifi hires di\n"
    "   charset_img.h con tools/mc_glyphs.py (rigenerare con lo script\n"
    "   se cambia il disegno dei pezzi). Stessi slot del charset:\n"
    "   glyph_mc[1] (neri) sostituisce i glyph 64-117, glyph_mc[0]\n"
    "   (bianchi) i glyph 118-171, quindi non occupa spazio nel\n"
    "   charset; i dati stanno in RODATA (MAIN, sotto $8800,\n"
    "   c64-chess.cfg). Coppie di bit: 00 = $D021 (contorno),\n"
    "   01 = $D022 (corpo dei bianchi), 10 = $D023 (corpo dei neri),\n"
    "   11 = color RAM (campo della casa). Ordine dei pezzi come in\n"
    "   piece_code(): pedone, cavallo, alfiere, torre, donna, re;\n"
    "   celle in ordine riga*3+colonna. */\n"
    "const unsigned char glyph_mc[2][6][9][8] = {\n")
for s, name in enumerate(("bianchi", "neri")):
    lines.append("    /* [%d] %s ($D022 / $D023) */\n    {\n" % (s, name))
    for p in range(6):
        lines.append("        /* pezzo %d */\n" % p)
        lines.append("        {\n")
        for c in range(9):
            lines.append("            {" + ", ".join("0x%02X" % b for b in mc[s][p][c]) + "},\n")
        lines.append("        },\n")
    lines.append("    },\n")
lines.append("};\n")

with open(DST, "w") as f:
    f.write("".join(lines))
print("OK: %s scritto (%d set x 6 pezzi x 9 celle x 8 byte)"
      % (DST, len(mc)))
