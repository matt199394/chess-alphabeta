/*
 * chess.c - motore scacchi: board, generazione mosse legali, valutazione,
 *           ricerca alpha-beta con quiescenza, regole di patta.
 *
 * Scelte pensate per cc65/C64:
 *   - board 0x88 da 128 byte (casella fuori scacchiera: sq & 0x88)
 *   - mosse da 16 bit, nessuna struct nelle liste
 *   - nessun float, nessun long nella ricerca (solo nei contatori)
 *   - liste di mosse e undo statici, indicizzati dal ply
 */

#include "chess.h"
#include "book.h"
#include <string.h>
#include <time.h>

/* board in XSEG per lasciare respiro al BSS sotto lo schermo (su C64
   l'accesso e' identico); new_game() la inizializza sempre per intero */
#pragma bss-name(push, "XSEG")
u8  board[128];
#pragma bss-name(pop)
/* Le variabili di stato piccole stanno nel segmento BSS (RAM a $8E80,
 * c64-chess.cfg, coda libera del charset: i glyph 208-255 sono
 * inutilizzati), azzerato dal crt0 come sempre; new_game()/think()
 * inizializzano comunque ciascuna variabile prima dell'uso. */
#pragma bss-name(push, "BSS")
u8  side;
u8  castle;
s8  epSq;
u8  halfmove;
u8  kingSq[2];
u16 posKey;
u8  gamePly;
u32 nodes;
/* stato del libro d'aperture: bookOn lo disattiva setup_custom_pos
   (posizione non standard). Il limite di ply e' gamePly: parte da 0 in
   new_game e si risincronizza da solo dopo l'undo (undo_pair riparte
   da new_game e ripiazza la storia con commit_move) */
static u8 bookOn;
static u8  histPly;                       /* ply della ricerca in corso */
static s16 evalWhite;
static s16 npm;          /* materiale non-pedone totale: serve per il finale */
static u8  inCheckFlag;
/* pollAbort nel BSS (azzerato = nessuna callback, stessa semantica):
   risparmia i 2 byte di DATA, preziosi sotto $8800 */
u8 (*pollAbort)(void);
#pragma bss-name(pop)

/* keyHist sta in XSEG (RAM a $9840-$BBB1, c64-chess.cfg) per tenere il
 * BSS sotto il charset a $8800; ogni voce e' scritta prima di essere
 * letta (reset_history() imposta keyHist[0]) */
#pragma bss-name(push, "XSEG")
u16 keyHist[MAXKEYS];
#pragma bss-name(pop)

/* I due buffer di ricerca (4800 byte) non stanno nel BSS sotto $8400:
   stanno in XSEG, regione RAM a $9840-$BBB1 (c64-chess.cfg). Il crt0
   non azzera XSEG: init_engine() li mette a zero esplicitamente. */
#pragma bss-name(push, "XSEG")
static u16 moveBuf[MAXPLY][MAXMOVES];
static s16 scoreBuf[MAXPLY][MAXMOVES];
#pragma bss-name(pop)

typedef struct {
    s16 eval;
    s16 npm;
    u8  captured;
    u8  capSq;
    u8  moved;
    u8  castle;
    s8  ep;
    u8  halfmove;
    u8  rookFrom;
    u8  rookTo;
    u16 key;
    u16 pawnKey;
} Undo;

/* undos in XSEG: su C64 l'accesso e' identico (tutta RAM) ma alleggerisce
   il BSS sotto lo schermo; init_engine() la azzera */
#pragma bss-name(push, "XSEG")
static Undo undos[MAXSEARCH];
#pragma bss-name(pop)

/* ------------------------------------------------------------------ */
/* tabelle                                                             */
/* ------------------------------------------------------------------ */

/* la tabella zobrist dei pezzi (1920 byte) sta nel segmento CSTAT, RAM
 * a $C000-$C8FF (regione CSTAT, c64-chess.cfg): XSEG non basta piu' a
 * contenere XSEG + PWNRAM (il codice della struttura pedoni a $9240) e
 * questa RAM e' libera sotto lo stack del C (crt0: sp parte da $D000 e
 * le frame cc65 sono poche decine di byte, la discesa resta sopra $CB00).
 * Come XSEG non viene azzerato dal crt0: init_engine() la riempie per
 * intero prima di ogni uso */
#pragma bss-name(push, "CSTAT")
static u16 zPiece[15][64];
#pragma bss-name(pop)

/* le altre tabelle zobrist e sq64 stanno in XSEG: init_engine() le
 * inizializza sempre prima dell'uso */
#pragma bss-name(push, "XSEG")
static u16 zCastle[16];
static u16 zEp[8];
static u16 zSide;
static u8  sq64[128];
/* history heuristic: [pezzo][casa di destinazione], valori 0..90 sempre
 * sotto il minimo MVV-LVA delle catture (100) e dei killer (95) */
static u8  histTab[15][64];
/* struttura pedoni: hash 16 bit (xor dei soli zPiece dei pedoni, mantenuto
 * da key_piece dentro make/unmake) + cache del punteggio di pawn_calc().
 * evaluate() gira a ogni foglia e una scansione completa delle case costa
 * troppo sul C64: il punteggio si ricalcola solo quando la struttura
 * pedoni cambia davvero. XSEG non viene azzerato dal crt0: init_engine()
 * azzera chiave e indice, refresh_eval() invalida la cache a ogni
 * ricostruzione della board (new_game, setup custom) */
static u16 pawnKey;
static u16 pawnCache[8][2];   /* [][0] = chiave, [][1] = punteggio (s16) */
static u8  pawnCi;            /* indice round-robin di rimpiazzo */
/* lavagne di lavoro di pawn_calc(): statiche e non ricorsive (ogni voce
   e' scritta prima di essere letta a ogni chiamata), in XSEG invece che
   sullo stack perche' cc65 con gli array locali genera aritmetica di
   frame che gonfia il codice oltre lo spazio disponibile. Le tabelle sono
   lunghe 10 con sentinelle ai bordi (0 e 9): le colonne reali stanno in
   1..8, cosi' i controlli f-1/f+1 non hanno casi speciali per le colonne
   a/d h. pwBBot sentinella = 8 (nessun pedone nero "avanti"), pwWTop = 0 */
static u8  pwWCnt[10], pwBCnt[10], pwWTop[10], pwBBot[10];
static u8  pwW, pwB, pwWt, pwBb;    /* temporanei di colonna */
#pragma bss-name(pop)

/* indice nelle tabelle posizionali: per il bianco la traversa va
   specchiata (indice = 56 - 8*traversa + colonna, cioe' XOR 0x38 sui
   bit di traversa), per il nero coincide con sq64. Prima era una
   tabella pstIdx[2][128] (256 byte di BSS): su C64 il BSS finiva
   oltre $8400 e corrompeva lo schermo. */
#define PSTIDX(c, sq) \
    ((u8)((c) == BLACK ? sq64[sq] : (u8)(sq64[sq] ^ 0x38)))

/* stato del re calcolato una volta per nodo. Le inchiodature stanno in
   slot per-ply: cosi' i nodi figli non contaminano quelli padri. Il vecchio
   schema a token ripristinato dopo ogni figlio riusava lo stesso valore di
   pinToken tra stati fratelli: is_legal leggeva inchiodature di un'altra
   posizione e rifiutava mosse legali (e il libro perdeva la validazione).
   XSEG non viene azzerato dal crt0: init_engine() azzera pinCnt */
#pragma bss-name(push, "XSEG")
static u8 pinCnt[MAXPLY];     /* quante case inchiodate per ply */
static u8 pinSq[MAXPLY][8];   /* case inchiodate (max una per direzione) */
static u8 pinKd[MAXPLY][8];   /* 1 = colonna, 2 = traversa,
                                 3 = diagonale \\, 4 = diagonale / */
#pragma bss-name(pop)

static const s16 pieceVal[7] = { 0, 100, 320, 330, 500, 900, 0 };

static const s8 qOff[8] = { 17, 16, 15, 1, -1, -15, -16, -17 };

static const s8 promoType[4] = { KNIGHT, BISHOP, ROOK, QUEEN };

/* tipo di linea per ogni direzione di qOff:
   0=+17 \\\\ , 1=+16 |, 2=+15 /, 3=+1 -, 4=-1 -, 5=-15 /, 6=-16 |, 7=-17 \\\\ */
static const u8 pinKindOfDir[8] = { 3, 1, 4, 2, 2, 4, 1, 3 };
/* 1 = direzione ortogonale (torre/donna), 0 = diagonale (alfiere/donna) */
static const u8 orthoDir[8] = { 0, 1, 0, 1, 1, 0, 1, 0 };

static const u8 castleMask[128] = {
    13, 15, 15, 15, 12, 15, 15, 14,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15,  15, 15, 15, 15, 15, 15, 15, 15,
     7, 15, 15, 15,  3, 15, 15, 11,  15, 15, 15, 15, 15, 15, 15, 15
};
/* tabelle posizionali: riga 0 = traversa 8 (prospettiva bianco) */
static const s8 pstPawn[64] = {
      0,  0,  0,  0,  0,  0,  0,  0,
     50, 50, 50, 50, 50, 50, 50, 50,
     10, 10, 20, 30, 30, 20, 10, 10,
      5,  5, 10, 30, 30, 10,  5,  5,
      0,  0,  0, 25, 25,  0,  0,  0,
      5, -5, -5,  5,  5, -5, -5,  5,
      5, 10, 10,-20,-20, 10, 10,  5,
      0,  0,  0,  0,  0,  0,  0,  0
};

static const s8 pstKnight[64] = {
    -50,-40,-30,-30,-30,-30,-40,-50,
    -40,-20,  0,  0,  0,  0,-20,-40,
    -30,  0, 10, 15, 15, 10,  0,-30,
    -30,  5, 15, 20, 20, 15,  5,-30,
    -30,  0, 15, 20, 20, 15,  0,-30,
    -30,  5, 10, 15, 15, 10,  5,-30,
    -40,-20,  0,  5,  5,  0,-20,-40,
    -50,-60,-30,-30,-30,-30,-60,-50
};

static const s8 pstBishop[64] = {
    -20,-10,-10,-10,-10,-10,-10,-20,
    -10,  0,  0,  0,  0,  0,  0,-10,
    -10,  0,  5, 10, 10,  5,  0,-10,
    -10,  5,  5, 10, 10,  5,  5,-10,
    -10,  0, 10, 10, 10, 10,  0,-10,
    -10, 10, 10, 10, 10, 10, 10,-10,
    -10,  5,  0,  0,  0,  0,  5,-10,
    -20,-10,-22,-10,-10,-22,-10,-20
};

static const s8 pstRook[64] = {
      0,  0,  0,  0,  0,  0,  0,  0,
      5, 10, 10, 10, 10, 10, 10,  5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
      0,  0,  0,  5,  5,  0,  0,  0
};

static const s8 pstQueen[64] = {
    -20,-10,-10, -5, -5,-10,-10,-20,
    -10,  0,  0,  0,  0,  0,  0,-10,
    -10,  0,  5,  5,  5,  5,  0,-10,
     -5,  0,  5,  5,  5,  5,  0, -5,
      0,  0,  5,  5,  5,  5,  0, -5,
    -10,  5,  5,  5,  5,  5,  0,-10,
    -10,  0,  5,  0,  0,  0,  0,-10,
    -20,-10,-10,  5, -5,-10,-10,-20
};

static const s8 pstKing[64] = {
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -20,-30,-30,-40,-40,-30,-30,-20,
    -10,-20,-20,-20,-20,-20,-20,-10,
     20, 20,  0,  0,  0,  0, 20, 20,
     20, 30, 30,-15,-15, -5, 50, 20
};

static const s8 pstKingEnd[64] = {
    -50,-40,-30,-20,-20,-30,-40,-50,
    -30,-20,-10,  0,  0,-10,-20,-30,
    -30,-10, 20, 30, 30, 20,-10,-30,
    -30,-10, 30, 40, 40, 30,-10,-30,
    -30,-10, 30, 40, 40, 30,-10,-30,
    -30,-10, 20, 30, 30, 20,-10,-30,
    -30,-30,  0,  0,  0,  0,-30,-30,
    -50,-30,-30,-30,-30,-30,-30,-50
};

static const s8 *pst_tab(u8 t)
{
    switch (t) {
        case PAWN:   return pstPawn;
        case KNIGHT: return pstKnight;
        case BISHOP: return pstBishop;
        case ROOK:   return pstRook;
        case QUEEN:  return pstQueen;
        default:     return pstKing;
    }
}

/* ------------------------------------------------------------------ */
/* inizializzazione                                                    */
/* ------------------------------------------------------------------ */

void init_engine(void)
{
    u8  t, sq, rank, file, q;
    u16 s = 0x1234;

    for (t = 0; t < 15; t++)
        for (sq = 0; sq < 64; sq++) {
            s = (u16)(s * 25173u + 13849u);
            zPiece[t][sq] = s;
        }
    for (t = 0; t < 16; t++) {
        s = (u16)(s * 25173u + 13849u);
        zCastle[t] = s;
    }
    for (t = 0; t < 8; t++) {
        s = (u16)(s * 25173u + 13849u);
        zEp[t] = s;
    }
    s = (u16)(s * 25173u + 13849u);
    zSide = s;

    for (rank = 0; rank < 8; rank++)
        for (file = 0; file < 8; file++) {
            sq = (u8)((rank << 4) | file);
            q = (u8)((rank << 3) | file);
            sq64[sq] = q;
        }

    /* XSEG non e' azzerato dal crt0 */
    memset(moveBuf, 0, sizeof(moveBuf));
    memset(scoreBuf, 0, sizeof(scoreBuf));
    memset(keyHist, 0, sizeof(keyHist));
    memset(histTab, 0, sizeof(histTab));
    memset(pinCnt, 0, sizeof(pinCnt));
    memset(undos, 0, sizeof(undos));
    memset(board, 0, sizeof(board));

    /* struttura pedoni: chiave a zero e cache invalidata con chiavi
       impossibili (0xFFFF non puo' coincidere con pawnKey = 0) */
    pawnKey = 0;
    pawnCi = 0;
    for (t = 0; t < 8; t++) pawnCache[t][0] = 0xFFFFu;
}

void new_game(void)
{
    u8 i;

    memset(board, 0, sizeof(board));
    board[0]  = MAKE_PIECE(ROOK, WHITE);
    board[1]  = MAKE_PIECE(KNIGHT, WHITE);
    board[2]  = MAKE_PIECE(BISHOP, WHITE);
    board[3]  = MAKE_PIECE(QUEEN, WHITE);
    board[4]  = MAKE_PIECE(KING, WHITE);
    board[5]  = MAKE_PIECE(BISHOP, WHITE);
    board[6]  = MAKE_PIECE(KNIGHT, WHITE);
    board[7]  = MAKE_PIECE(ROOK, WHITE);

    board[112] = MAKE_PIECE(ROOK, BLACK);
    board[113] = MAKE_PIECE(KNIGHT, BLACK);
    board[114] = MAKE_PIECE(BISHOP, BLACK);
    board[115] = MAKE_PIECE(QUEEN, BLACK);
    board[116] = MAKE_PIECE(KING, BLACK);
    board[117] = MAKE_PIECE(BISHOP, BLACK);
    board[118] = MAKE_PIECE(KNIGHT, BLACK);
    board[119] = MAKE_PIECE(ROOK, BLACK);

    for (i = 0; i < 8; i++) {
        board[16 + i] = MAKE_PIECE(PAWN, WHITE);
        board[96 + i] = MAKE_PIECE(PAWN, BLACK);
    }

    side = WHITE;
    castle = C_WK | C_WQ | C_BK | C_BQ;
    epSq = -1;
    halfmove = 0;
    kingSq[WHITE] = 4;
    kingSq[BLACK] = 116;
    refresh_eval();
    compute_key();
    reset_history();
    bookOn = 1;
}

/* installa la posizione disegnata dall'editor (gia' in board[]) come
 * partita: individua i re, concede l'arrocco solo se re e torri stanno
 * sulle case di partenza. Ritorna 0 = ok, 1 = non ci sono esattamente
 * i due re, 2 = il re del lato non di turno e' in presa (il trante lo
 * catturerebbe subito: posizione illegale) */
static u8 attacked(u8 sq, u8 by);   /* definita sotto */

u8 setup_custom_pos(u8 stm)
{
    u8 sq, wk = 0xFF, bk = 0xFF, nwk = 0, nbk = 0;

    for (sq = 0; sq < 128; sq++) {
        if (sq & 0x88) continue;
        if (board[sq] == MAKE_PIECE(KING, WHITE)) { wk = sq; nwk++; }
        else if (board[sq] == MAKE_PIECE(KING, BLACK)) { bk = sq; nbk++; }
    }
    if (nwk != 1 || nbk != 1) return 1;

    kingSq[WHITE] = wk;
    kingSq[BLACK] = bk;
    side = stm;
    castle = 0;
    if (board[4] == MAKE_PIECE(KING, WHITE)) {
        if (board[7]   == MAKE_PIECE(ROOK, WHITE)) castle |= C_WK;
        if (board[0]   == MAKE_PIECE(ROOK, WHITE)) castle |= C_WQ;
    }
    if (board[116] == MAKE_PIECE(KING, BLACK)) {
        if (board[119] == MAKE_PIECE(ROOK, BLACK)) castle |= C_BK;
        if (board[112] == MAKE_PIECE(ROOK, BLACK)) castle |= C_BQ;
    }
    epSq = -1;
    halfmove = 0;
    refresh_eval();
    compute_key();
    reset_history();
    bookOn = 0;              /* posizione custom: il libro non si applica */

    if (attacked(kingSq[stm ^ 1], stm)) return 2;
    return 0;
}

void reset_history(void)
{
    gamePly = 0;
    histPly = 0;
    keyHist[0] = posKey;
}

void compute_key(void)
{
    u8 sq, p;

    posKey = 0;
    for (sq = 0; sq < 128; sq++) {
        if (sq & 0x88) continue;
        p = board[sq];
        if (p) posKey ^= zPiece[p][sq64[sq]];
    }
    posKey ^= zCastle[castle];
    if (epSq >= 0) posKey ^= zEp[epSq & 7];
    if (side == BLACK) posKey ^= zSide;
}

/* ------------------------------------------------------------------ */
/* attacco                                                             */
/* ------------------------------------------------------------------ */

static u8 attacked(u8 sq, u8 by)
{
    VLOCAL u8 s, p;

    /* pedoni: un pedone bianco attacca sq da sq-15/sq-17 */
    if (by == WHITE) {
        s = (u8)(sq - 15);
        if (!(s & 0x88) && board[s] == MAKE_PIECE(PAWN, WHITE)) return 1;
        s = (u8)(sq - 17);
        if (!(s & 0x88) && board[s] == MAKE_PIECE(PAWN, WHITE)) return 1;
    } else {
        s = (u8)(sq + 15);
        if (!(s & 0x88) && board[s] == MAKE_PIECE(PAWN, BLACK)) return 1;
        s = (u8)(sq + 17);
        if (!(s & 0x88) && board[s] == MAKE_PIECE(PAWN, BLACK)) return 1;
    }

/* il cavallo e il re si controllano con offset costanti srotolati:
   su 6502 costa meno di una tabella indicizzata (niente moltipliche) */
#define CHK(O,T) { s = (u8)(sq + (O)); \
        if (!(s & 0x88) && board[s] == MAKE_PIECE((T), by)) return 1; }
    CHK(33, KNIGHT) CHK(31, KNIGHT) CHK(18, KNIGHT) CHK(14, KNIGHT)
    CHK(-33, KNIGHT) CHK(-31, KNIGHT) CHK(-18, KNIGHT) CHK(-14, KNIGHT)
    CHK(17, KING) CHK(16, KING) CHK(15, KING) CHK(1, KING)
    CHK(-1, KING) CHK(-15, KING) CHK(-16, KING) CHK(-17, KING)
#undef CHK

#define RAY(O,T1,T2) \
    s = (u8)(sq + (O)); \
    while (!(s & 0x88)) { \
        p = board[s]; \
        if (p) { \
            if (PC(p) == by && (PT(p) == (T1) || PT(p) == (T2))) return 1; \
            break; \
        } \
        s = (u8)(s + (O)); \
    }
    RAY(17, BISHOP, QUEEN) RAY(15, BISHOP, QUEEN)
    RAY(-15, BISHOP, QUEEN) RAY(-17, BISHOP, QUEEN)
    RAY(16, ROOK, QUEEN) RAY(-16, ROOK, QUEEN)
    RAY(1, ROOK, QUEEN) RAY(-1, ROOK, QUEEN)
#undef RAY
    return 0;
}

u8 in_check(void)
{
    return attacked(kingSq[side], (u8)(side ^ 1));
}

/* ------------------------------------------------------------------ */
/* generazione mosse                                                   */
/* ------------------------------------------------------------------ */

/* NB: su cc65 le locali finiscono sullo stack software e ogni accesso
   diventa un (sp),y: per le funzioni calde conviene tenerle in BSS.
   gen_moves non e' ricorsiva, quindi e' sicuro. */
#pragma bss-name(push, "BSS")
static u8 gm_n;
#pragma bss-name(pop)
#ifndef USE_ASM_MOVEGEN
static u8 gm_rank, gm_file, gm_sq, gm_p, gm_t, gm_c, gm_to;
#endif

/* add_move come macro: su 6502 la chiamata costava piu' dello store */
#if MAXMOVES < 256
#define ADD_MOVE(mv) do { if ((u16)gm_n < (u16)MAXMOVES) { list[gm_n] = (mv); gm_n++; } } while (0)
#else
#define ADD_MOVE(mv) do { list[gm_n] = (mv); gm_n++; } while (0)
#endif

#ifdef USE_ASM_MOVEGEN
/* implementata in gen6502.s */
u8 asm_caps;
u8 __fastcall__ gen_moves6502(u16 *list);
#endif

#ifndef USE_ASM_MOVEGEN
static void add_promos(u16 *list, u8 from, u8 to)
{
    u16 b = (u16)(from | (to << 7));
    ADD_MOVE((u16)(b | (PROMO_Q << 14)));
    ADD_MOVE((u16)(b | (PROMO_R << 14)));
    ADD_MOVE((u16)(b | (PROMO_B << 14)));
    ADD_MOVE((u16)(b | (PROMO_N << 14)));
}
#endif

/* arrocco: generato a parte (serve attacked()), usato anche dal path asm */
static void add_castling(u16 *list)
{
    if (side == WHITE && kingSq[WHITE] == 4) {
        if ((castle & C_WK) && !board[5] && !board[6] &&
            !attacked(4, BLACK) && !attacked(5, BLACK))
            ADD_MOVE(MK_MOVE(4, 6, 0));
        if ((castle & C_WQ) && !board[1] && !board[2] && !board[3] &&
            !attacked(4, BLACK) && !attacked(3, BLACK))
            ADD_MOVE(MK_MOVE(4, 2, 0));
    } else if (side == BLACK && kingSq[BLACK] == 116) {
        if ((castle & C_BK) && !board[117] && !board[118] &&
            !attacked(116, WHITE) && !attacked(117, WHITE))
            ADD_MOVE(MK_MOVE(116, 118, 0));
        if ((castle & C_BQ) && !board[113] && !board[114] && !board[115] &&
            !attacked(116, WHITE) && !attacked(115, WHITE))
            ADD_MOVE(MK_MOVE(116, 114, 0));
    }
}

u8 gen_moves(u16 *list, u8 capsOnly)
{
#ifdef USE_ASM_MOVEGEN
    asm_caps = capsOnly;
    gm_n = gen_moves6502(list);
    if (!capsOnly) add_castling(list);
    return gm_n;
#else
    gm_n = 0;

    for (gm_rank = 0; gm_rank < 8; gm_rank++) {
        for (gm_file = 0; gm_file < 8; gm_file++) {
            gm_sq = (u8)((gm_rank << 4) | gm_file);
            gm_p = board[gm_sq];
            if (!gm_p) continue;
            gm_c = PC(gm_p);
            if (gm_c != side) continue;
            gm_t = PT(gm_p);

            if (gm_t == PAWN) {
                if (gm_c == WHITE) {
                    gm_to = (u8)(gm_sq + 16);
                    if (!(gm_to & 0x88) && !board[gm_to]) {
                        if (gm_rank == 6) add_promos(list, gm_sq, gm_to);
                        else {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            if (gm_rank == 1) {
                                gm_to = (u8)(gm_sq + 32);
                                if (!board[gm_to]) ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        }
                    }
                    gm_to = (u8)(gm_sq + 15);
                    if (!(gm_to & 0x88)) {
                        if (board[gm_to]) {
                            if (PC(board[gm_to]) != gm_c) {
                                if (gm_rank == 6) add_promos(list, gm_sq, gm_to);
                                else ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        } else if (epSq >= 0 && gm_to == (u8)epSq) {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                        }
                    }
                    gm_to = (u8)(gm_sq + 17);
                    if (!(gm_to & 0x88)) {
                        if (board[gm_to]) {
                            if (PC(board[gm_to]) != gm_c) {
                                if (gm_rank == 6) add_promos(list, gm_sq, gm_to);
                                else ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        } else if (epSq >= 0 && gm_to == (u8)epSq) {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                        }
                    }
                } else {
                    gm_to = (u8)(gm_sq - 16);
                    if (!(gm_to & 0x88) && !board[gm_to]) {
                        if (gm_rank == 1) add_promos(list, gm_sq, gm_to);
                        else {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            if (gm_rank == 6) {
                                gm_to = (u8)(gm_sq - 32);
                                if (!board[gm_to]) ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        }
                    }
                    gm_to = (u8)(gm_sq - 15);
                    if (!(gm_to & 0x88)) {
                        if (board[gm_to]) {
                            if (PC(board[gm_to]) != gm_c) {
                                if (gm_rank == 1) add_promos(list, gm_sq, gm_to);
                                else ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        } else if (epSq >= 0 && gm_to == (u8)epSq) {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                        }
                    }
                    gm_to = (u8)(gm_sq - 17);
                    if (!(gm_to & 0x88)) {
                        if (board[gm_to]) {
                            if (PC(board[gm_to]) != gm_c) {
                                if (gm_rank == 1) add_promos(list, gm_sq, gm_to);
                                else ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                            }
                        } else if (epSq >= 0 && gm_to == (u8)epSq) {
                            ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0));
                        }
                    }
                }
            } else if (gm_t == KNIGHT) {
#define JUMP(O) { \
                gm_to = (u8)(gm_sq + (O)); \
                if (!(gm_to & 0x88)) { \
                    gm_p = board[gm_to]; \
                    if ((!gm_p || PC(gm_p) != gm_c) && (!capsOnly || gm_p)) \
                        ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0)); \
                } }
                JUMP(33) JUMP(31) JUMP(18) JUMP(14)
                JUMP(-33) JUMP(-31) JUMP(-18) JUMP(-14)
#undef JUMP
            } else if (gm_t == KING) {
#define STEP(O) { \
                gm_to = (u8)(gm_sq + (O)); \
                if (!(gm_to & 0x88)) { \
                    gm_p = board[gm_to]; \
                    if ((!gm_p || PC(gm_p) != gm_c) && (!capsOnly || gm_p)) \
                        ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0)); \
                } }
                STEP(17) STEP(16) STEP(15) STEP(1)
                STEP(-1) STEP(-15) STEP(-16) STEP(-17)
#undef STEP
            } else {
#define SLIDE(O) \
                gm_to = (u8)(gm_sq + (O)); \
                while (!(gm_to & 0x88)) { \
                    gm_p = board[gm_to]; \
                    if (gm_p) { \
                        if (PC(gm_p) != gm_c) ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0)); \
                        break; \
                    } \
                    if (!capsOnly) ADD_MOVE(MK_MOVE(gm_sq, gm_to, 0)); \
                    gm_to = (u8)(gm_to + (O)); \
                }
                if (gm_t == BISHOP) {
                    SLIDE(17) SLIDE(15) SLIDE(-15) SLIDE(-17)
                } else if (gm_t == ROOK) {
                    SLIDE(16) SLIDE(-16) SLIDE(1) SLIDE(-1)
                } else {
                    SLIDE(17) SLIDE(16) SLIDE(15) SLIDE(1)
                    SLIDE(-1) SLIDE(-15) SLIDE(-16) SLIDE(-17)
                }
#undef SLIDE
            }
        }
    }

    add_castling(list);
    return gm_n;
#endif
}

/* ------------------------------------------------------------------ */
/* make / unmake                                                       */
/* ------------------------------------------------------------------ */

static s16 pval(u8 p, u8 sq)
{
    s16 v;
    if (!p) return 0;
    v = (s16)(pieceVal[PT(p)] + pst_tab(PT(p))[PSTIDX(PC(p), sq)]);
    return (PC(p) == WHITE) ? v : (s16)(-v);
}

static u8 is_promo(u16 m)
{
    return (u8)(PT(board[M_FROM(m)]) == PAWN &&
                (M_TO(m) >= 112 || M_TO(m) < 16));
}

static void key_piece(u8 sq, u8 pc)
{
    if (pc) {
        posKey ^= zPiece[pc][sq64[sq]];
        /* le chiamate in make_move coprono gia' partenze, arrivi, catture
           (anche en passant) e promozioni: la stessa mossa aggiorna
           l'hash della sola struttura pedoni */
        if (PT(pc) == PAWN) pawnKey ^= zPiece[pc][sq64[sq]];
    }
}

static void make_move(u16 m)
{
    VLOCAL Undo *u;
    VLOCAL u8 from, to, pr, pc, cap, t, c, capSq, np, r;

    u = &undos[histPly];
    from = M_FROM(m); to = M_TO(m); pr = M_PROMO(m);
    pc = board[from];

    /* salva lo stato PRIMA di toccare la chiave */
    u->castle   = castle;
    u->ep       = epSq;
    u->halfmove = halfmove;
    u->moved    = pc;
    u->rookFrom = 0xFF;
    u->rookTo   = 0xFF;
    u->key      = posKey;
    u->pawnKey  = pawnKey;
    u->eval     = evalWhite;
    u->npm      = npm;

    t = PT(pc);
    c = PC(pc);
    cap = board[to];
    capSq = to;

    if (t == PAWN && cap == 0 && epSq >= 0 && to == (u8)epSq) {
        /* en passant */
        capSq = (u8)((c == WHITE) ? (to - 16) : (to + 16));
        cap = board[capSq];
        board[capSq] = 0;
        key_piece(capSq, cap);
        evalWhite = (s16)(evalWhite - pval(cap, capSq));
        if (PT(cap) != PAWN && PT(cap) != KING) npm = (s16)(npm - pieceVal[PT(cap)]);
    } else if (cap) {
        key_piece(to, cap);
        evalWhite = (s16)(evalWhite - pval(cap, to));
        if (PT(cap) != PAWN && PT(cap) != KING) npm = (s16)(npm - pieceVal[PT(cap)]);
    }
    u->captured = cap;
    u->capSq = capSq;

    board[from] = 0;
    board[to] = pc;
    key_piece(from, pc);
    key_piece(to, pc);
    evalWhite = (s16)(evalWhite + pval(pc, to) - pval(pc, from));

    if (t == PAWN && (to >= 112 || to < 16)) {
        np = MAKE_PIECE(promoType[pr], c);
        board[to] = np;
        key_piece(to, pc);
        key_piece(to, np);
        evalWhite = (s16)(evalWhite + pval(np, to) - pval(pc, to));
        npm = (s16)(npm + pieceVal[promoType[pr]]);
    }
    if (t == PAWN || cap) halfmove = 0;
    else halfmove++;             /* altrimenti la ripetizione/50 mosse non
                                    vengono mai raggiunte: halfmove resta 0 */

    if (t == KING) {
        kingSq[c] = to;
        if (to == (u8)(from + 2)) {
            u->rookFrom = (u8)(to + 1);
            u->rookTo = (u8)(to - 1);
        } else if (from >= 2 && to == (u8)(from - 2)) {
            u->rookFrom = (u8)(to - 2);
            u->rookTo = (u8)(to + 1);
        }
        if (u->rookFrom != 0xFF) {
            r = board[u->rookFrom];
            board[u->rookFrom] = 0;
            board[u->rookTo] = r;
            key_piece(u->rookFrom, r);
            key_piece(u->rookTo, r);
            evalWhite = (s16)(evalWhite + pval(r, u->rookTo) - pval(r, u->rookFrom));
        }
    }

    posKey ^= zCastle[castle];
    castle = (u8)(castle & castleMask[from] & castleMask[to]);
    posKey ^= zCastle[castle];

    if (epSq >= 0) posKey ^= zEp[epSq & 7];
    if (t == PAWN && to == (u8)(from + 32)) epSq = (s8)(from + 16);
    else if (t == PAWN && from >= 32 && to == (u8)(from - 32)) epSq = (s8)(from - 16);
    else epSq = -1;
    if (epSq >= 0) posKey ^= zEp[epSq & 7];

    side ^= 1;
    posKey ^= zSide;

    histPly++;
    keyHist[(u16)gamePly + (u16)histPly] = posKey;
}

static void unmake_move(u16 m)
{
    VLOCAL Undo *u;
    VLOCAL u8 from, to;

    from = M_FROM(m); to = M_TO(m);

    histPly--;
    u = &undos[histPly];
    side ^= 1;

    board[from] = u->moved;
    board[to] = 0;
    if (u->captured) board[u->capSq] = u->captured;
    if (u->rookFrom != 0xFF) {
        board[u->rookFrom] = board[u->rookTo];
        board[u->rookTo] = 0;
    }
    if (PT(u->moved) == KING) kingSq[PC(u->moved)] = from;

    castle = u->castle;
    epSq = u->ep;
    halfmove = u->halfmove;
    posKey = u->key;
    pawnKey = u->pawnKey;
    evalWhite = u->eval;
    npm = u->npm;
}

u8 push_move(u16 m)
{
    u8 me = side;

    make_move(m);
    if (attacked(kingSq[me], side)) {
        unmake_move(m);
        return 0;
    }
    return 1;
}

void pop_move(u16 m)
{
    unmake_move(m);
}

void commit_move(u16 m)
{
    u16 i;

    make_move(m);
    gamePly++;
    histPly = 0;
    /* La ricerca scrive keyHist[gamePly + histPly] fino a
       gamePly + (MAXSEARCH - 1): compatta PRIMA che gamePly possa
       far sforare il buffer (il vecchio limite MAXKEYS-4 era troppo
       alto e con gamePly=315 + 9 ply scriveva oltre keyHist[319]). */
    if (gamePly >= (u8)(MAXKEYS - MAXSEARCH - 1)) {
        /* compatta la storia: restano le ultime 64 posizioni */
        for (i = 0; i < 64; i++) keyHist[i] = keyHist[gamePly - 63 + i];
        gamePly = 63;
    }
}


/* ------------------------------------------------------------------ */
/* legalita' rapida: scacco e inchiodature calcolati una volta per nodo */
/* ------------------------------------------------------------------ */

static void compute_king_info(u8 ply)
{
    VLOCAL u8 s, p, t, k, d, first, us, them, np;
    VLOCAL s8 off;

    us = side;
    them = (u8)(side ^ 1);
    k = kingSq[us];
    inCheckFlag = attacked(k, them);
    np = 0;

    for (d = 0; d < 8; d++) {
        off = qOff[d];
        first = 0xFF;
        s = (u8)(k + off);
        while (!(s & 0x88)) {
            p = board[s];
            if (p) {
                if (first == 0xFF) {
                    if (PC(p) != us) break;
                    first = s;
                } else {
                    if (PC(p) == them) {
                        t = PT(p);
                        if (orthoDir[d] ? (t == ROOK || t == QUEEN)
                                        : (t == BISHOP || t == QUEEN)) {
                            if (np < 8) {
                                pinSq[ply][np] = first;
                                pinKd[ply][np] = pinKindOfDir[d];
                                np++;
                            }
                        }
                    }
                    break;
                }
            }
            s = (u8)(s + off);
        }
    }
    pinCnt[ply] = np;
}

/* versione lenta e sempre corretta: applica, verifica, annulla */
static u8 test_legal(u16 m)
{
    VLOCAL u8 me;

    me = side;

    make_move(m);
    if (attacked(kingSq[me], (u8)(me ^ 1))) {
        unmake_move(m);
        return 0;
    }
    unmake_move(m);
    return 1;
}

/* applica la mossa e la tiene: un solo make, usato quando serve il test
   completo (sotto scacco) o per l'en passant */
static u8 push_legal(u16 m)
{
    VLOCAL u8 me;

    me = side;

    make_move(m);
    if (attacked(kingSq[me], (u8)(me ^ 1))) {
        unmake_move(m);
        return 0;
    }
    return 1;
}

/* filtro veloce: usa scacco e inchiodature del nodo corrente */
static u8 is_legal(u16 m, u8 ply)
{
    VLOCAL u8 from, to, pc, kind, i;

#ifdef FORCE_SLOW_LEGAL
    return test_legal(m);          /* usato solo dai test differenziali */
#else
    if (inCheckFlag) return test_legal(m);

    from = M_FROM(m);
    to = M_TO(m);
    pc = board[from];

    if (PT(pc) == KING) {
        VLOCAL u8 ok;
        /* il re va tolto dalla scacchiera: puo' scoprire una linea */
        board[from] = 0;
        ok = (u8)(!attacked(to, (u8)(side ^ 1)));
        board[from] = pc;
        return ok;
    }

    kind = 0;
    for (i = 0; i < pinCnt[ply]; i++)
        if (pinSq[ply][i] == from) { kind = pinKd[ply][i]; break; }
    if (kind) {
        switch (kind) {
        case 1:  return (u8)((from & 7) == (to & 7));
        case 2:  return (u8)((from >> 4) == (to >> 4));
        case 3:  return (u8)(((from >> 4) - (from & 7)) == ((to >> 4) - (to & 7)));
        default: return (u8)(((from >> 4) + (from & 7)) == ((to >> 4) + (to & 7)));
        }
    }

    /* l'en passant puo' scoprire il re anche senza pedone inchiodato */
    if (PT(pc) == PAWN && epSq >= 0 && to == (u8)epSq) return test_legal(m);
    return 1;
#endif
}

u8 legal_moves(u16 *list)
{
    u8 n, i, k = 0;

    n = gen_moves(list, 0);
    compute_king_info(0);
    for (i = 0; i < n; i++)
        if (is_legal(list[i], 0)) {
            list[k] = list[i];
            k++;
        }
    return k;
}

#pragma bss-name(push, "XSEG")
static u16 hlBuf[MAXMOVES];
static u16 pmList[MAXMOVES];
#pragma bss-name(pop)

/* mossa del libro per la posizione corrente (MOVE_NONE se fuori libro):
   un solo passaggio con campionamento a serbatoio; le coppie della
   tabella sono gia' uniche (mkbook scarta i duplicati), quindi la
   scelta e' uniforme tra le aperture distinte. La mossa e' sempre
   verificata contro i legali: una collisione della chiave a 16 bit non
   puo' produrre mosse illegali. */
u16 book_probe(void)
{
    static u16 bookRnd;   /* LCG: sonde ravvicinate non ripetono la scelta */
    u16 i, r, sel = MOVE_NONE;
    u8 n, j, total = 0;

    if (!bookOn || gamePly >= BOOK_MAXPLY) return MOVE_NONE;
    n = legal_moves(pmList);
    bookRnd = (u16)(bookRnd * 25173u + 13849u + (u16)clock());
    for (i = 0; i < bookCount; i++) {
        if (bookTab[i].key != posKey) continue;
        for (j = 0; j < n && pmList[j] != bookTab[i].move; j++);
        if (j >= n) continue;
        total++;
        /* numero fresco per ogni voce (serve al campionamento a serbatoio:
           con un solo valore la scelta diventerebbe non uniforme) e xorshift
           16 bit (7,9,8) per mescolare i bit prima del modulo */
        bookRnd = (u16)(bookRnd * 25173u + 13849u);
        r = bookRnd;
        r = (u16)(r ^ (r << 7));
        r = (u16)(r ^ (r >> 9));
        r = (u16)(r ^ (r << 8));
        if ((u16)(r % total) == 0) sel = bookTab[i].move;
    }
    if (!total) bookOn = 0;
    return sel;
}

u8 has_legal_moves(void)
{
    return (u8)(legal_moves(hlBuf) != 0);
}

/* ------------------------------------------------------------------ */
/* struttura pedoni + refresh: segmento PWNCODE                        */
/* ------------------------------------------------------------------ */

/* PWNCODE sta nella RAM a $9240-$983F (regione PWNRAM, c64-chess.cfg):
   e' il primo tratto di XRAM2, che si sposta in su. Il CODE sotto $8800
   non ha piu' spazio, questa SI' e il file PRG resta lineare sotto $A000
   (cresce solo dei byte della regione). Il pawnKey e la cache stanno in
   XSEG; le funzioni qui sono chiamate da evaluate/refresh (mai dallo
   schermo) come gia' fanno repetition_count/fifty_moves in EVALCODE.
   I pragma sono ignorati da gcc (solo warning su PC). */
#pragma code-name(push, "PWNCODE")
#pragma rodata-name(push, "PWNCODE")

/* bonus pedone passato per traversa di avanzamento (bianco: r = 1..6,
   nero: 7 - r): cresce veloce vicino alla promessa, 0 sulle traverse
   impossibili per un pedone. dblPen/isoPen indicizzate per numero di
   pedoni: raddoppiati -12 per pedone in eccesso, isolati -14 a pedone */
static const s8 passBonus[8] = { 0, 2, 6, 14, 28, 50, 80, 0 };
static const s8 dblPen[8]    = { 0, 12, 24, 36, 48, 60, 72, 84 };
static const s8 isoPen[9]    = { 0, 14, 28, 42, 56, 70, 84, 98, 112 };

static s16 pawn_calc(void)
{
    u8 f, r, s, p;
    s16 v;

    for (f = 0; f < 10; f++) {
        pwWCnt[f] = 0; pwBCnt[f] = 0;
        pwWTop[f] = 0; pwBBot[f] = 8;
    }
    /* una colonna alla volta: il bianco piu' spinto e' l'ultimo visto
       (le traverse crescono), il nero piu' avanzato e' il primo visto */
    for (f = 0; f < 8; f++) {
        pwW = 0; pwB = 0; pwWt = 0; pwBb = 8;
        for (r = 0, s = f; r < 8; r++, s += 16) {
            p = board[s];
            if (!p || PT(p) != PAWN) continue;
            if (PC(p) == WHITE) { pwW++; pwWt = r; }
            else { if (pwB == 0) pwBb = r; pwB++; }
        }
        pwWCnt[f + 1] = pwW; pwBCnt[f + 1] = pwB;
        pwWTop[f + 1] = pwWt; pwBBot[f + 1] = pwBb;
    }
    /* penalita' e passati nella stessa passata: il bianco in colonna f
       alla traversa r e' passato se non esiste pedone nero (traversa < r)
       in f-1..f+1, cioe' pwBBot >= r su tutte; per il nero vale il
       simmetrico con pwWTop <= r. Bonus solo al pedone piu' avanzato */
    v = 0;
    for (f = 1; f < 9; f++) {
        r = pwWTop[f];
        if (pwWCnt[f]) {
            v = (s16)(v - dblPen[pwWCnt[f] - 1]);
            if (pwWCnt[f - 1] == 0 && pwWCnt[f + 1] == 0)
                v = (s16)(v - isoPen[pwWCnt[f]]);
            if (pwBBot[f - 1] >= r && pwBBot[f] >= r && pwBBot[f + 1] >= r)
                v = (s16)(v + passBonus[r]);
        }
        r = pwBBot[f];
        if (pwBCnt[f]) {
            v = (s16)(v + dblPen[pwBCnt[f] - 1]);
            if (pwBCnt[f - 1] == 0 && pwBCnt[f + 1] == 0)
                v = (s16)(v + isoPen[pwBCnt[f]]);
            if (pwWTop[f - 1] <= r && pwWTop[f] <= r && pwWTop[f + 1] <= r)
                v = (s16)(v - passBonus[7 - r]);
        }
    }
    return v;
}

/* cache a 8 voci indicizzata dal pawnKey: il punteggio dipende solo dalla
   struttura pedoni, quindi ogni struttura si calcola una volta per ricerca
   anche se evaluate() gira a migliaia di foglie */
static s16 pawn_struct(void)
{
    u8 i;
    s16 v;

    for (i = 0; i < 8; i++)
        if (pawnCache[i][0] == pawnKey)
            return (s16)pawnCache[i][1];
    v = pawn_calc();
    pawnCache[pawnCi][0] = pawnKey;
    pawnCache[pawnCi][1] = (u16)v;
    pawnCi = (u8)((pawnCi + 1) & 7);
    return v;
}

void refresh_eval(void)
{
    u8 rank, file, sq, p, t, i;

    evalWhite = 0;
    npm = 0;
    pawnKey = 0;
    for (rank = 0; rank < 8; rank++)
        for (file = 0; file < 8; file++) {
            sq = (u8)((rank << 4) | file);
            p = board[sq];
            if (!p) continue;
            evalWhite = (s16)(evalWhite + pval(p, sq));
            t = PT(p);
            if (t != PAWN && t != KING) npm = (s16)(npm + pieceVal[t]);
            else if (t == PAWN) pawnKey ^= zPiece[p][sq64[sq]];
        }
    /* cache invalidata con chiavi impossibili rispetto al pawnKey
       corrente: nessun falso hit dopo setup, new_game o undo di coppia */
    for (i = 0; i < 8; i++) pawnCache[i][0] = (u16)(pawnKey ^ 0xFFFFu);
    pawnCi = 0;
}

#pragma rodata-name(pop)
#pragma code-name(pop)

/* ------------------------------------------------------------------ */
/* valutazione                                                         */
/* ------------------------------------------------------------------ */

s16 evaluate(void)
{
    VLOCAL s16 v;
    VLOCAL u8 iw, ib;

    v = evalWhite;

    v = (s16)(v + pawn_struct());

    if (npm <= 1300) {
        iw = (u8)(sq64[kingSq[WHITE]] ^ 0x38);
        ib = sq64[kingSq[BLACK]];
        v = (s16)(v + pstKingEnd[iw] - pstKing[iw]);
        v = (s16)(v - (pstKingEnd[ib] - pstKing[ib]));
    }
    return (side == WHITE) ? v : (s16)(-v);
}

/* ------------------------------------------------------------------ */
/* regole di patta                                                     */
/* ------------------------------------------------------------------ */

/* repetition_count e fifty_moves stanno nel segmento EVALCODE
   ($8F08-$8FFF, glyph 225-255 inutilizzati): il CODE e' pieno e queste
   due funzioni sono chiamate solo da search/think, mai dallo schermo.
   I pragma sono ignorati da gcc (solo warning su PC). */
#pragma code-name(push, "EVALCODE")
u8 repetition_count(void)
{
    u8 i, cnt = 0;
    u16 base = (u16)((u16)gamePly + (u16)histPly);
    u16 lim = halfmove;

    /* la chiave contiene il lato al tratto: bastano le posizioni a
       distanza pari (meta' del lavoro), e sotto le 8 semimosse una
       ripetizione e' impossibile */
    if (halfmove < 8) return 0;
    if (lim > base) lim = base;
    for (i = 2; i <= lim; i += 2)
        if (keyHist[base - i] == keyHist[base]) cnt++;
    return cnt;
}

u8 fifty_moves(void)
{
    return (u8)(halfmove >= 100);
}
#pragma code-name(pop)

u8 insufficient_material(void)
{
    u8 rank, file, sq, p, t, c;
    u8 nw = 0, nb = 0, bw = 0, bb = 0, bwcol = 0, bbcol = 0;

    for (rank = 0; rank < 8; rank++)
        for (file = 0; file < 8; file++) {
            sq = (u8)((rank << 4) | file);
            p = board[sq];
            if (!p) continue;
            t = PT(p);
            c = PC(p);
            if (t == PAWN || t == ROOK || t == QUEEN) return 0;
            if (t == KNIGHT) {
                if (c == WHITE) nw++; else nb++;
            } else if (t == BISHOP) {
                if (c == WHITE) { bw++; bwcol = (u8)(((rank + file) & 1)); }
                else            { bb++; bbcol = (u8)(((rank + file) & 1)); }
            }
        }

    if (nw + nb + bw + bb == 0) return 1;      /* K vs K */
    if (nw + nb + bw + bb == 1) return 1;      /* K+pezzo minore vs K */
    if (nw == 0 && nb == 0 && bw == 1 && bb == 1 && bwcol == bbcol)
        return 1;                              /* alfieri dello stesso colore */
    if (nw == 2 && nb == 0 && bw == 0 && bb == 0) return 1;  /* KNN vs K */
    return 0;
}

/* ------------------------------------------------------------------ */
/* ricerca                                                             */
/* ------------------------------------------------------------------ */

/* thinkSeconds nel BSS (azzerato = nessun limite, come dall'inizializzatore):
   quiesceMax resta in DATA perche' i test host non chiamano set_level() */
u8 quiesceMax = 4;      /* profondita' massima della quiescenza */
u8 thinkSeconds;        /* 0 = nessun limite di tempo */

/* killer in XSEG (vedi undos); think() la azzera a ogni ricerca */
#pragma bss-name(push, "XSEG")
static u16 killer[MAXPLY][2];   /* mosse che hanno causato un taglio */
#pragma bss-name(pop)

/* stato di ricerca in BSS (RAM a $8E80, vedi in cima al file): think()
   inizializza
   tutto prima dell'uso */
#pragma bss-name(push, "BSS")
u8 thinkDepth;          /* ultima profondita' completata */
static u32 nodeLimit;
static u32 deadlineTicks;
static u8  stopFlag;
static u16 prevBest;
#pragma bss-name(pop)

static void time_check(void)
{
    if (deadlineTicks && (nodes & 0x0F) == 0 && (u32)clock() >= deadlineTicks)
        stopFlag = 1;
}

static s16 move_score(u16 m)
{
    VLOCAL u8 from, to, pc, cap;
    VLOCAL s16 s;

    from = M_FROM(m); to = M_TO(m);
    pc = board[from]; cap = board[to];
    s = 0;

    if (cap) s = (s16)(10 * pieceVal[PT(cap)] - pieceVal[PT(pc)]);
    else if (PT(pc) == PAWN && epSq >= 0 && to == (u8)epSq)
        s = (s16)(10 * pieceVal[PAWN] - pieceVal[PAWN]);
    if (PT(pc) == PAWN && (to >= 112 || to < 16))
        s = (s16)(s + 800 + pieceVal[promoType[M_PROMO(m)]]);
    return s;
}

static void pick_swap(u16 *list, s16 *sc, u8 i, u8 bj)
{
    VLOCAL u16 tm;
    VLOCAL s16 ts;
    tm = list[i]; list[i] = list[bj]; list[bj] = tm;
    ts = sc[i];   sc[i] = sc[bj];     sc[bj] = ts;
}

static u8 is_tactical(u16 m)
{
    VLOCAL u8 to, pc;

    to = M_TO(m);
    pc = board[M_FROM(m)];

    if (board[to]) return 1;
    if (PT(pc) == PAWN) {
        if (to >= 112 || to < 16) return 1;              /* promozione */
        if (epSq >= 0 && to == (u8)epSq) return 1;       /* en passant */
    }
    return 0;
}

/* porta davanti le mosse tattiche: cosi' l'ordinamento alpha-beta
   costa O(n) invece di O(n^2) su tutte le mosse */
static u8 partition_tactical(u16 *list, u8 n)
{
    VLOCAL u8 i, k;
    VLOCAL u16 t;

    k = 0;

    for (i = 0; i < n; i++)
        if (is_tactical(list[i])) {
            t = list[i]; list[i] = list[k]; list[k] = t;
            k++;
        }
    return k;
}

/* sposta mv in posizione pos (se presente in [pos,n)) */
static u8 promote_move(u16 *list, u8 n, u8 pos, u16 mv)
{
    VLOCAL u8 j;
    VLOCAL u16 t;

    for (j = pos; j < n; j++)
        if (list[j] == mv) {
            t = list[j]; list[j] = list[pos]; list[pos] = t;
            return (u8)(pos + 1);
        }
    return pos;
}

static u16 pick(u16 *list, s16 *sc, u8 n, u8 i)
{
    VLOCAL u8 j, bj;
    VLOCAL s16 bs, v;

    bj = i; bs = -30000;

    for (j = i; j < n; j++) {
        v = sc[j];
        if (v > bs) { bs = v; bj = j; }
    }
    pick_swap(list, sc, i, bj);
    return list[i];
}

static u16 pick_root(u16 *list, s16 *sc, u8 n, u8 i, u16 pref)
{
    static u8 j, bj;
    static s16 bs, v;

    bj = i; bs = -30000;

    for (j = i; j < n; j++) {
        v = sc[j];
        if (list[j] == pref) v = (s16)(v + 20000);
        if (v > bs) { bs = v; bj = j; }
    }
    pick_swap(list, sc, i, bj);
    return list[i];
}

static s16 quiesce(s16 alpha, s16 beta, u8 ply, u8 qd)
{
    u16 *list;
    s16 *sc;
    u8 n, i, from, to, pc, chk, legal = 0;
    u16 m;
    s16 stand = 0, score, best;

    nodes++;
    if (nodes >= nodeLimit) { stopFlag = 1; return alpha; }
    time_check();
    if (stopFlag) return alpha;
    if (ply >= (u8)(MAXPLY - 1) || qd >= quiesceMax) return evaluate();

    list = moveBuf[ply];
    sc = scoreBuf[ply];
    n = gen_moves(list, 1);
    compute_king_info(ply);
    chk = inCheckFlag;

    if (chk) {
        /* sotto scacco: niente stand-pat, si cercano tutte le evasioni */
        n = gen_moves(list, 0);
        best = -EVAL_INF;
    } else {
        stand = evaluate();
        if (stand >= beta) return beta;
        if (stand > alpha) alpha = stand;
        best = alpha;
    }

    for (i = 0; i < n; i++) sc[i] = move_score(list[i]);
    for (i = 0; i < n; i++) {
        m = pick(list, sc, n, i);
        if (!chk) {
            from = M_FROM(m);
            to = M_TO(m);
            pc = board[from];
            if (PT(pc) != PAWN && board[to] &&
                (s16)(stand + pieceVal[PT(board[to])] + 200) <= alpha)
                continue;
        }
        if (chk) {
            if (!push_legal(m)) continue;
        } else {
            if (!is_legal(m, ply)) continue;
            make_move(m);
        }
        legal = 1;
        score = (s16)(-quiesce((s16)-beta, (s16)-alpha, (u8)(ply + 1), (u8)(qd + 1)));
        unmake_move(m);
        inCheckFlag = chk;
        if (stopFlag) return alpha;
        if (score > best) best = score;
        if (best > alpha) alpha = best;
        if (alpha >= beta) return beta;
    }
    if (chk && !legal) return (s16)(-(EVAL_MATE - (s16)ply));
    return best;
}

static s16 search(s8 depth, s16 alpha, s16 beta, u8 ply)
{
    u16 *list;
    s16 *sc;
    u8 n, i, k, kq, chk, legal = 0, ord, first = 1;
    u16 m;
    s16 score, best = -EVAL_INF, ev, fut;
    s8 dd;

    nodes++;
    if (nodes >= nodeLimit) { stopFlag = 1; return 0; }
    time_check();
    if (stopFlag) return 0;
    if (ply >= (u8)(MAXPLY - 1)) return evaluate();
    if (halfmove >= 100) return 0;
    if (halfmove >= 8 && repetition_count()) return 0;
    if (depth <= 0) return quiesce(alpha, beta, ply, 0);

    list = moveBuf[ply];
    sc = scoreBuf[ply];
    n = gen_moves(list, 0);
    compute_king_info(ply);
    chk = inCheckFlag;
    if (chk) depth = (s8)(depth + 1);    /* estensione scacco */
    dd = (s8)(depth - 1);

    /* reverse futility: con shallow depth, se la statica e' gia' sopra
       beta di un buon margine la ricerca non puo' recuperare: taglia.
       Solo fuori scacco e lontano dalle beta da matto. */
    if (!chk && depth <= 3 && beta < EVAL_MATE - 200) {
        ev = evaluate();
        if (ev >= (s16)(beta + depth * 120)) return ev;
    }

    /* null-move (R=2): con molto materiale non-pedone lo zugzwang e'
       remoto; esclude anche i nodei sotto scacco e le beta da matto */
    if (!chk && depth >= 3 && npm > 1300 && beta < EVAL_MATE - 200) {
        u16 svKey = posKey;
        s8  svEp = epSq;
        u8  svHalf = halfmove;

        side ^= 1;
        posKey ^= zSide;
        if (epSq >= 0) posKey ^= zEp[epSq & 7];
        epSq = -1;
        halfmove++;
        score = (s16)(-search((s8)(depth - 3), (s16)(-beta),
                              (s16)(-(beta - 1)), (u8)(ply + 1)));
        side ^= 1;
        posKey = svKey;
        epSq = svEp;
        halfmove = svHalf;
        inCheckFlag = chk;
        if (stopFlag) return 0;
        if (score >= beta) return beta;
    }

    k = partition_tactical(list, n);
    for (i = 0; i < k; i++) sc[i] = move_score(list[i]);
    kq = k;
    if (killer[ply][0]) kq = promote_move(list, n, kq, killer[ply][0]);
    if (killer[ply][1]) kq = promote_move(list, n, kq, killer[ply][1]);
    if (kq > k) {
        sc[k] = 95;              /* i killer stanno sopra la history */
        if (kq > k + 1) sc[k + 1] = 95;
    }
    ord = k;
    if (depth >= 2) {
        /* dai nodi a depth 2 in su ordina anche le tranquille con la
           history: il costo della selezione e' ripagato dai tagli */
        ord = n;
        for (i = kq; i < n; i++)
            sc[i] = (s16)histTab[board[M_FROM(list[i])]][sq64[M_TO(list[i])]];
    }
    /* futility a depth 1: le tranquille che non recuperano il margine
       non vengono prese in considerazione. Solo fuori scacco e solo
       dopo aver giocato almeno una mossa legale (i verificatori di
       matto/stallo restano corretti). */
    fut = (!chk && depth == 1) ? (s16)(evaluate() + 200) : EVAL_INF;
    for (i = 0; i < n; i++) {
        u8 quiet, red;

        m = pick(list, sc, ord, i);
        quiet = (u8)(!is_tactical(m));  /* prima di make: legge board[] */
        if (quiet && !chk && legal && fut <= alpha) continue;
        if (chk) {
            if (!push_legal(m)) continue;
        } else {
            if (!is_legal(m, ply)) continue;
            make_move(m);
        }
        legal = 1;
        if (first) {
            first = 0;
            /* prima mossa legale: finestra completa */
            score = (s16)(-search(dd, (s16)-beta, (s16)-alpha, (u8)(ply + 1)));
        } else {
            /* LMR: le tranquille oltre la quarta, fuori scacco, si cercano
               ridotte di 1 ply. Se la riduzione smentisce (score > alpha) la
               re-search PVS sotto riparte comunque a profondita' piena. */
            red = (u8)(quiet && !chk && depth >= 3 && i >= 3 && i >= kq);
            score = (s16)(-search((s8)(dd - red), (s16)(-(alpha + 1)),
                                  (s16)-alpha, (u8)(ply + 1)));
            /* PVS: re-search a finestra completa solo se batte alpha */
            if (!stopFlag && score > alpha && score < beta)
                score = (s16)(-search(dd, (s16)-beta, (s16)-alpha,
                                      (u8)(ply + 1)));
        }
        unmake_move(m);
        inCheckFlag = chk;
        if (stopFlag) return 0;
        if (score > best) best = score;
        if (best > alpha) alpha = best;
        if (alpha >= beta) {
            if (quiet) {                    /* killer e history: solo tranquille */
                /* history limitata: l'incremento netto e' bonus - v/4, cosi'
                   il valore si assesta verso 4*bonus senza incollarsi al
                   tetto come la vecchia saturazione (a depth 8 il bonus 64
                   esauriva la scala 0..90 in due tagli). Nessuna moltiplica
                   o divisione: solo shift */
                u8 pc2 = board[M_FROM(m)];
                u8 *hp = &histTab[pc2][sq64[M_TO(m)]];
                s16 hv = (s16)((s16)*hp + (s16)((dd + 1) * (dd + 1))
                               - (s16)(*hp >> 2));
                *hp = (u8)((hv > 90) ? 90 : hv);
                killer[ply][1] = killer[ply][0];
                killer[ply][0] = m;
            }
            break;
        }
    }
    if (!legal) return chk ? (s16)(-(EVAL_MATE - (s16)ply)) : 0;
    return best;
}

u16 think(u8 maxDepth, u32 maxNodes, s16 *score)
{
    /* la radice usa moveBuf[0]/scoreBuf[0]: search() e quiesce() partono
       sempre da ply >= 1 e non toccano mai il ply 0 */
    u16 *const rootList = moveBuf[0];
    s16 *const rootSc = scoreBuf[0];
    u8 n, i, d;
    u16 m, bestMove;
    s16 alpha, best, s;

    nodes = 0;
    thinkDepth = 0;
    stopFlag = 0;
    nodeLimit = (maxNodes == 0) ? 0xFFFFFFFFUL : maxNodes;
    deadlineTicks = 0;
    if (thinkSeconds)
        deadlineTicks = (u32)clock() + (u32)thinkSeconds * (u32)CLOCKS_PER_SEC;
    histPly = 0;
    prevBest = 0;

    n = legal_moves(rootList);
    if (n == 0) { *score = 0; return MOVE_NONE; }

    for (i = 0; i < n; i++) rootSc[i] = move_score(rootList[i]);
    bestMove = rootList[0];
    *score = 0;

    for (d = 1; d <= maxDepth; d++) {
        u8 first = 1;

        alpha = -EVAL_INF;
        best = -EVAL_INF;
        for (i = 0; i < n; i++) {
            m = pick_root(rootList, rootSc, n, i, prevBest);
            if (pollAbort && pollAbort()) { histPly = 0; return THINK_ABORT; }
            if (!push_move(m)) continue;
            if (first) {
                first = 0;
                s = (s16)(-search((s8)(d - 1), (s16)-EVAL_INF, (s16)-alpha, 1));
            } else {
                /* PVS alla radice: finestra nulla, ritenta se batte alpha */
                s = (s16)(-search((s8)(d - 1), (s16)(-(alpha + 1)),
                                  (s16)-alpha, 1));
                if (!stopFlag && s > alpha)
                    s = (s16)(-search((s8)(d - 1), (s16)-EVAL_INF,
                                      (s16)-alpha, 1));
            }
            pop_move(m);
            if (stopFlag) break;
            if (s > best) { best = s; bestMove = m; }
            if (best > alpha) alpha = best;
        }
        if (stopFlag) break;
        *score = best;
        thinkDepth = d;
        prevBest = bestMove;
        if (best >= EVAL_MATE - 200 || best <= -(EVAL_MATE - 200)) break;
        if (maxNodes && nodes >= maxNodes) break;
    }

    histPly = 0;
    return bestMove;
}

/* ------------------------------------------------------------------ */
/* parsing mosse                                                       */
/* ------------------------------------------------------------------ */

static char lowerc(char ch)
{
    if (ch >= 'A' && ch <= 'Z') return (char)(ch - 'A' + 'a');
    return ch;
}

u16 parse_move(const char *s)
{
    char f1, r1, f2, r2;
    u8 from, to, promo = PROMO_Q;
    u8 n, i;

    /* pmList in XSEG: un buffer MAXMOVES nel BSS sballerebbe lo schermo */

    while (*s == ' ' || *s == '\t') s++;
    f1 = lowerc(*s);
    if (f1 < 'a' || f1 > 'h') return MOVE_NONE;
    s++;
    r1 = *s;
    if (r1 < '1' || r1 > '8') return MOVE_NONE;
    s++;
    if (*s == '-' || *s == 'x' || *s == ' ' || *s == ':') s++;
    f2 = lowerc(*s);
    if (f2 < 'a' || f2 > 'h') return MOVE_NONE;
    s++;
    r2 = *s;
    if (r2 < '1' || r2 > '8') return MOVE_NONE;
    s++;
    switch (lowerc(*s)) {
        case 'n': promo = PROMO_N; break;
        case 'b': promo = PROMO_B; break;
        case 'r': promo = PROMO_R; break;
        case 'q': promo = PROMO_Q; break;
        default: break;
    }

    from = (u8)(((r1 - '1') << 4) | (f1 - 'a'));
    to   = (u8)(((r2 - '1') << 4) | (f2 - 'a'));

    n = legal_moves(pmList);
    for (i = 0; i < n; i++) {
        if (M_FROM(pmList[i]) != from || M_TO(pmList[i]) != to) continue;
        if (is_promo(pmList[i])) {
            if (M_PROMO(pmList[i]) == promo) return pmList[i];
        } else {
            return pmList[i];
        }
    }
    return MOVE_NONE;
}
