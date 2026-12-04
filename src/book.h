/* Libro d'aperture: triple (chiave Zobrist lo/hi, mossa) generate sul PC
   con tools/mkbook.c (le tabelle zobrist sono un LCG deterministico,
   quindi le chiavi coincidono con quelle del C64; la chiave effettiva
   e' a 24 bit: key + keyHi). Ogni mossa del libro viene comunque
   verificata contro legal_moves(): una collisione a 24 bit e' comunque
   cosi' rara da essere trascurabile, ma il filtro di legalita' resta. */
#ifndef BOOK_H
#define BOOK_H

#include "chess.h"

typedef struct { u16 key; u8 keyHi; u16 move; } BookEntry;

extern const BookEntry bookTab[];
extern const u16 bookCount;

#define BOOK_MAXPLY 20          /* semimosse massime in libro */

u16 book_probe(void);           /* MOVE_NONE se fuori libro */

#endif
