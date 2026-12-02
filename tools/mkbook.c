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
 * e C64. Ogni mossa e' validata contro legal_moves().
 */
#include <stdio.h>
#include <string.h>
#include "chess.h"
#include "book.h"

/* stub: il generatore non usa il libro, serve solo a soddisfare i
 * riferimenti di book_probe() dentro chess.c */
const BookEntry bookTab[1] = { {0, 0} };
const u16 bookCount = 0;

int main(void)
{
    char line[512], *tok;
    unsigned n = 0;
    u16 m;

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
            printf("    {0x%04X,0x%04X},\n", posKey, m);
            n++;
            commit_move(m);
        }
    }
    printf("};\nconst u16 bookCount = %u;\n", n);
    printf("#pragma rodata-name(pop)\n");
    return 0;
}
