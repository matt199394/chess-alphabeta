/* Libro d'aperture: coppie (chiave Zobrist, mossa) generate sul PC con
   tools/mkbook.c (le tabelle zobrist sono un LCG deterministico, quindi
   le chiavi coincidono con quelle del C64). Ogni mossa del libro viene
   comunque verificata contro legal_moves(): una collisione della chiave
   a 16 bit puo' al peggio proporre una mossa legale fuori contesto. */
#ifndef BOOK_H
#define BOOK_H

#include "chess.h"

typedef struct { u16 key; u16 move; } BookEntry;

extern const BookEntry bookTab[];
extern const u16 bookCount;

#define BOOK_MAXPLY 20          /* semimosse massime in libro */

u16 book_probe(void);           /* MOVE_NONE se fuori libro */

#endif
