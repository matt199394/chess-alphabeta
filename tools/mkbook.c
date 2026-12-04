/* Generatore del libro d'aperture - da compilare ed eseguire sul PC:
 *
 *     gcc -O2 -Isrc tools/mkbook.c src/chess.c -o /tmp/mkbook
 *     /tmp/mkbook < tools/book_lines.txt > src/book.c
 *
 * Nota: chess.c e' gia' compilato una prima volta per HOST senza
 * book.c: il generatore definisce degli stub di bookTab/bookCount.
 *
 * Le linee di apertura sono in notazione coordinate ("e2e4 e7e5 ...",
 * arrocco come mossa del re "e1g1", promozione "e7e8q"). Le chiavi
 * Zobrist usano l'LCG deterministico di init_engine(), identico su PC
 * e C64. Ogni mossa e' validata contro legal_moves(). Le coppie
 * (chiave, mossa) duplicate vengono scartate: la scelta del libro e'
 * uniforme tra le mosse distinte. Bianco apre con e4/d4/c4/Cf3/b3;
 * il nero ha sempre una risposta da libro (difesa) a ogni prima
 * mossa del libro.
 */
#include <stdio.h>
#include <string.h>
#include "chess.h"
#include "book.h"

/* stub: il generatore non usa il libro, serve solo a soddisfare i
 * riferimenti di book_probe() dentro chess.c */
const BookEntry bookTab[1] = { {0, 0, 0} };
const u16 bookCount = 0;

int main(void)
{
    char line[512], *tok;
    unsigned n = 0;
    u16 m, tab[4096][3], i;

    init_engine();
    printf("/* Generato da tools/mkbook.c con tools/book_lines.txt:\n"
           "   non modificare a mano, rigenerare con il tool. */\n"
           "#include \"book.h\"\n"
           "#pragma rodata-name(push, \"BOOK\")\n"
           "const BookEntry bookTab[] = {\n");
    while (fgets(line, sizeof line, stdin)) {
        new_game();
        for (tok = strtok(line, " \t\r\n"); tok; tok = strtok(NULL, " \t\r\n")) {
            m = parse_move(tok);
            if (m == MOVE_NONE) {
                fprintf(stderr, "illegale: %s\n", tok);
                break;
            }
            /* dedup: le coppie ripetute (prefissi comuni) peserebbero
               la scelta; cosi' book_probe() campiona in modo uniforme
               tra le aperture distinte e le voci coprono piu' albero */
            for (i = 0; i < n && (tab[i][0] != posKey ||
                                  tab[i][1] != posKeyHi ||
                                  tab[i][2] != m); i++);
            if (i < n) { commit_move(m); continue; }
            tab[n][0] = posKey;
            tab[n][1] = posKeyHi;
            tab[n][2] = m;
            printf("    {0x%04X,0x%02X,0x%04X},\n", posKey, posKeyHi, m);
            n++;
            commit_move(m);
        }
    }
    printf("};\nconst u16 bookCount = %u;\n", n);
    printf("#pragma rodata-name(pop)\n");
    return 0;
}
