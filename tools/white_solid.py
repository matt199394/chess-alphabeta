#!/usr/bin/env python3
"""Rigenera i glyph dei pezzi bianchi in src/charset_img.h come figure
piene: bianco(set) = NOT nero(set). I neri (glyph 64-125, corpo a bit 0
disegnato con $D021) restano intatti; i bianchi (glyph 118-171) vengono
riscritti con il corpo a bit 1: a runtime draw_square() colora di bianco
la cella, quindi il pezzo appare pieno su fondo $D021 (scuro).

Idempotente: legge il set nero dall'immagine stessa, quindi rieseguire
lo script dà sempre lo stesso risultato.

Uso: python3 tools/white_solid.py
"""
import re
import sys

PATH = "src/charset_img.h"
BLACK_BASE, WHITE_BASE, N = 64, 118, 54

with open(PATH) as f:
    src = f.read()

vals = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", src)]
if len(vals) != 2048:
    sys.exit("charset_img.h: attesi 2048 byte, trovati %d" % len(vals))

# riscrittura con inversione byte a byte
out = list(vals)
for i in range(N):
    sb = BLACK_BASE * 8 + i * 8
    db = WHITE_BASE * 8 + i * 8
    for b in range(8):
        out[db + b] = vals[sb + b] ^ 0xFF

# ricostruisce il file mantenendo il layout a 16 byte per riga
head = src.split("const unsigned char charset_img[2048] = {")[0]
head = head.replace(
    "caricata dal PRG direttamente a $8800 tramite il segmento CHARDAT\n"
    "   (c64-chess.cfg), quindi install_charset() non esiste piu'.",
    "caricata dal PRG direttamente a $8800 tramite il segmento CHARDAT\n"
    "   (c64-chess.cfg), quindi install_charset() non esiste piu'. I pezzi\n"
    "   bianchi (glyph 118-171) sono l'inversione dei neri: corpo pieno a\n"
    "   bit 1, colorato di bianco da draw_square() su fondo $D021.",
)

lines = []
for i in range(0, 2048, 16):
    lines.append("    " + ", ".join("0x%02X" % v for v in out[i:i + 16]) + ",")
new = head + "const unsigned char charset_img[2048] = {\n" + "\n".join(lines) + "\n};\n#pragma rodata-name(pop)\n"

with open(PATH, "w") as f:
    f.write(new)
print("OK: glyph 118-171 riscritti come inversione dei neri 64-125")
