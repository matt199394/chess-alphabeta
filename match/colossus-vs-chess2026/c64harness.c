/* Harness PC per il motore di Chess 2026 (stesso chess.c/book.c del PRG C64).
 * Protocollo su stdin/stdout:
 *   new            -> nuova partita (libro attivo)          -> "ok"
 *   move <uci>     -> applica la mossa dell'avversario      -> "ok" | "illegal"
 *   go             -> mossa: "book <uci>" | "best <uci>" | "nomoves"
 *   state          -> "side <w|b> ply <n>"
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "chess.h"

u16 book_probe(void); /* non dichiarata in chess.h */

static void sq_name(u8 sq, char *out)
{
    out[0] = (char)('a' + (sq & 7));
    out[1] = (char)('1' + (sq >> 4));
}

static void move_uci(u16 m, char *out)
{
    static const char pc[4] = { '?', 'b', 'r', 'q' }; /* PROMO_N..PROMO_Q */
    sq_name(M_FROM(m), out);
    out[2] = '\0';
    sq_name(M_TO(m), out + 2);
    out[4] = '\0';
    if (M_PROMO(m)) { out[4] = pc[M_PROMO(m)]; out[5] = '\0'; }
}

/* Parametri via environment:
 *   CHESS2026_MOVETIME  secondi per mossa (default 5)
 *   C64_NPS             nodi/secondo simulati del C64: il limite di ricerca
 *                       diventa nps*movetime (default 400). 0 = senza cap
 *                       (velocita' PC, il motore arriva sempre a depth 8). */

int main(void)
{
    char line[256], uci[8];
    int movetime = getenv("CHESS2026_MOVETIME") ? atoi(getenv("CHESS2026_MOVETIME")) : 5;
    long nps = getenv("C64_NPS") ? atol(getenv("C64_NPS")) : 400;
    init_engine();
    new_game();
    setvbuf(stdout, NULL, _IONBF, 0);

    while (fgets(line, sizeof line, stdin)) {
        if (strncmp(line, "new", 3) == 0) {
            new_game();
            printf("ok\n");
        } else if (strncmp(line, "move", 4) == 0) {
            char mv[16];
            if (sscanf(line + 4, "%15s", mv) != 1) { printf("illegal\n"); continue; }
            u16 m = parse_move(mv);
            if (m == MOVE_NONE) {
                printf("illegal\n");
#ifdef DIAG
                {   /* diagnostica: FEN + legali al momento del rifiuto */
                    u16 lst[MAXMOVES]; u8 n, i;
                    int r, f, run = 0;
                    for (r = 7; r >= 0; r--) {
                        for (f = 0; f < 8; f++) {
                            u8 p = board[r * 16 + f];
                            if (!p) { run++; continue; }
                            if (run) { fputc((char)('0' + run), stderr); run = 0; }
                            { static const char t[8] = " PNBRQK?";
                              char c = t[PT(p)]; if (PC(p)) c = (char)(c - 'A' + 'a'); fputc(c, stderr); }
                        }
                        if (run) { fputc((char)('0' + run), stderr); run = 0; }
                        if (r) fputc('/', stderr);
                    }
                    fprintf(stderr, " DIAG %s %s [%s%s%s%s] K=%d/%d legali:", mv,
                           side == 0 ? "w" : "b",
                           castle & C_WK ? "K" : "", castle & C_WQ ? "Q" : "",
                           castle & C_BK ? "k" : "", castle & C_BQ ? "q" : "",
                           (int)kingSq[0], (int)kingSq[1]);
                    n = legal_moves(lst);
                    for (i = 0; i < n; i++) {
                        char u[8];
                        u[0] = (char)('a' + (M_FROM(lst[i]) & 7));
                        u[1] = (char)('1' + (M_FROM(lst[i]) >> 4));
                        u[2] = (char)('a' + (M_TO(lst[i]) & 7));
                        u[3] = (char)('1' + (M_TO(lst[i]) >> 4));
                        u[4] = 0;
                        fprintf(stderr, " %s", u);
                    }
                    fprintf(stderr, "\n");
                }
#endif
            }
            else { commit_move(m); printf("ok\n"); }
        } else if (strncmp(line, "go", 2) == 0) {
            if (!has_legal_moves()) { printf("nomoves\n"); continue; }
            u16 m = book_probe();
            if (m != MOVE_NONE) {
                commit_move(m);
                move_uci(m, uci);
                printf("book %s\n", uci);
                continue;
            }
            thinkSeconds = (u8)(movetime + 30);  /* solo sicurezza: il cap vero sono i nodi */
            quiesceMax = 6;
            s16 score = 0;
            u32 cap = (nps > 0) ? (u32)nps * (u32)movetime : 0;
            m = think(8, cap, &score);
            if (m == MOVE_NONE || m == THINK_ABORT) printf("nomove\n");
            else {
                commit_move(m);
                move_uci(m, uci);
                printf("best %s %d depth %u nodes %lu\n", uci, (int)score,
                       (unsigned)thinkDepth, (unsigned long)nodes);
            }
        } else if (strncmp(line, "state", 5) == 0) {
            printf("side %s ply %u\n", side == 0 ? "w" : "b", (unsigned)gamePly);
        } else if (strncmp(line, "dump", 4) == 0) {
            int i;
            for (int r = 7; r >= 0; r--) {
                for (int f = 0; f < 8; f++) {
                    u8 p = board[r * 16 + f];
                    char c = '.';
                    if (p) {
                        static const char t[8] = " PNBRQK?";
                        c = t[PT(p)];
                        if (PC(p)) c = (char)(c - 'A' + 'a');
                    }
                    putchar(c);
                }
            }
            printf("\n");
        } else if (strncmp(line, "fen", 3) == 0) {
            int r, f, run = 0;
            for (r = 7; r >= 0; r--) {
                for (f = 0; f < 8; f++) {
                    u8 p = board[r * 16 + f];
                    if (!p) { run++; continue; }
                    if (run) { putchar((char)('0' + run)); run = 0; }
                    static const char t[8] = " PNBRQK?";
                    char c = t[PT(p)];
                    if (PC(p)) c = (char)(c - 'A' + 'a');
                    putchar(c);
                }
                if (run) { putchar((char)('0' + run)); run = 0; }
                if (r) putchar('/');
            }
            printf(" %s [%s%s%s%s] ep=%d hm=%u ply=%u kings=%d/%d\n", side == 0 ? "w" : "b",
                   castle & C_WK ? "K" : "", castle & C_WQ ? "Q" : "",
                   castle & C_BK ? "k" : "", castle & C_BQ ? "q" : "",
                   (int)epSq, (unsigned)halfmove, (unsigned)gamePly,
                   (int)kingSq[0], (int)kingSq[1]);
        } else if (strncmp(line, "quit", 4) == 0) {
            break;
        }
    }
    return 0;
}
