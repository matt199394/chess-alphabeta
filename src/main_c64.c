/* UI C64 - scacchiera 3x3 con pezzi disegnati (charset custom in banca VIC 2).
   Schermo a $BC00, charset a $8800; il pannello dei testi sta a sinistra.
   In banca 2 il VIC vede RAM ovunque tranne $9000-$9FFF (char ROM): lo
   schermo sta in cima al banco ($BC00-$BFFF) e il programma col BSS possono
   arrivare fino al charset a $8800 (controllare build/c64.map). */
#include <conio.h>      /* cgetc, kbhit */
#include <c64.h>
#include <peekpoke.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "chess.h"
#include "book.h"
#include "charset_img.h"

/* stato UI in XSEG: il BSS sotto $8800 e' scarso, questa RAM e' libera.
   E' una struct unica perche' XSEG NON viene azzerato dal crt0 (solo il
   BSS): main() la azzera con un solo memset all'avvio. I nomi restano
   gli stessi grazie alle #define qui sotto; i campi hanno il prefisso
   s_ perche' cc65 ri-espande una macro il cui nome coincide con il campo
   usato come argomento di un'altra macro (ui.ui.x). */
#pragma bss-name(push, "XSEG")
static struct {
    u8  s_flip;
    u8  s_level;
    u8  s_aiVsAi;                 /* 1 = partita AI (bianco) contro AI (nero) */
    u8  s_customMode;             /* 1 = partita da posizione custom (gia' in board[]) */
    u8  s_h1, s_h2;               /* ultima mossa (0xFF = nessuna) */
    u8  s_lastMover;              /* colore di chi ha fatto l'ultima mossa */
    u8  s_depth;
    u32 s_nodeLimit;
    u8  s_joyCursor;              /* casa 0x88 del cursore joystick */
    u8  s_joyFrom;                /* casa selezionata (0xFF = nessuna) */
    u8  s_human;                  /* colore dell'umano */
    s16 s_aiScore;
    u32 s_aiTicks;
    u16 s_histBase;               /* semimosse scartate dall'inizio partita */
    u8  s_histN;
    u16 s_histLen;                /* semimosse totali della partita */
    u8  s_emptyBoard;             /* 1 = disegna la scacchiera senza pezzi (menu) */
    u32 s_plSec, s_aiSec;         /* cronometri */
    u32 s_segT0;                  /* clock() all'apertura del segmento */
    u32 s_lastShown;              /* ultimo secondo mostrato (refresh live) */
    u8  s_segWho;
} ui;
#pragma bss-name(pop)
#define flip        ui.s_flip
#define level       ui.s_level
#define aiVsAi      ui.s_aiVsAi
#define customMode  ui.s_customMode
#define h1          ui.s_h1
#define h2          ui.s_h2
#define lastMover   ui.s_lastMover
#define depth       ui.s_depth
#define nodeLimit   ui.s_nodeLimit
#define joyCursor   ui.s_joyCursor
#define joyFrom     ui.s_joyFrom
#define human       ui.s_human
#define aiScore     ui.s_aiScore
#define aiTicks     ui.s_aiTicks
#define histBase    ui.s_histBase
#define histN       ui.s_histN
#define histLen     ui.s_histLen
#define emptyBoard  ui.s_emptyBoard
#define plSec       ui.s_plSec
#define aiSec       ui.s_aiSec
#define segT0       ui.s_segT0
#define lastShown   ui.s_lastShown
#define segWho      ui.s_segWho

static u8 ai1Level = 2;           /* livello AI 1 (bianco) */
static u8 ai2Level = 2;           /* livello AI 2 (nero) */
static u8 humanSel = WHITE;       /* colore umano scelto nel menu (PLAY lo ripristina dopo una partita AI vs AI) */

/* lo stile pezzi (0 = hires, 1 = multicolor) sta fuori dalla struct:
   XSEG e' pieno al byte (c64-chess.cfg) mentre il BSS ha ancora spazio;
   il crt0 azzera il BSS, quindi all'avvio si parte in hires */
#pragma bss-name(push, "BSS")
static u8 s_mc;
#pragma bss-name(pop)
#define mcMode      s_mc

/* cronologia per l'elenco e l'undo: ultime HIST_MAX semimosse, coppie
 * allineate (lo scarto avviene a due a due) */
#define HIST_MAX 22
#define HIST_LEN 224               /* semimosse conservate per l'undo (112 mosse) */

/* storia completa della partita, in XSEG (RAM a $9240-$BBE9, vedi
 * c64-chess.cfg): la finestra del display tiene solo le ultime HIST_MAX
 * semimosse, ma l'undo deve poter rigiocare da posizione iniziale anche
 * a partita lunga */
#pragma bss-name(push, "XSEG")
static u16 gameHist[HIST_LEN];
#pragma bss-name(pop)

/* richieste speciali di get_human_move (non sono mosse legali: > 13 bit) */
#define UNDO_REQ ((u16)0xFFFE)
#define MENU_REQ ((u16)0xFFFD)

/* layout: schermo in banca VIC 2, scacchiera 3x3 caratteri per casa */
#define SCR_BASE   0xBC00         /* memoria schermo (in cima al banco VIC 2) */
#define COL_BASE   0xD800         /* Color RAM (fissa) */
#define CHR_BASE   0x8800         /* charset custom */

#define BOARD_X    14             /* colonna prima casa */
#define BOARD_Y    1              /* riga prima casa */
#define FILE_ROW   0              /* etichette colonne in alto */
#define RANK_COL_L 13             /* etichetta traversa sinistra */
#define RANK_COL_R 38             /* etichetta traversa destra */

#define TIME_YOU_ROW 2             /* pannello: cronometri CIA-TOD */
#define TIME_AI_ROW  3
#define MAT_YOU_ROW 4              /* pannello: bilancio materiale */
#define MAT_AI_ROW  5
#define MAT_BAL_ROW 6
#define CHECK_ROW  7
#define HIST_HEAD  8               /* intestazione elenco mosse */
#define HIST_COLROW 9              /* testate delle due colonne */
#define HIST_ROW   10
#define HIST_ROWS  11
#define PROMPT_ROW 21
#define MSG_ROW    22
#define OVER_ROW   23
#define OVER_KEY_ROW 24
#define PANEL_W    13             /* larghezza del pannello sinistro (colonne 0..12) */

/* ---- stile pezzi: hires / multicolor ------------------------------
   In MC le coppie di bit valgono: 00 = $D021 (contorno), 01 = $D022
   (corpo dei bianchi), 10 = $D023 (corpo dei neri), 11 = color RAM
   (campo della casa). Con MCM attivo la color RAM accetta solo i
   colori 0-7: i grigi della scacchiera hires diventano giallo/verde. */
#define MC_BODY_WHITE COLOR_WHITE
#define MC_BODY_BLACK COLOR_BLACK
#define MC_SQ_DARK    COLOR_GREEN
#define MC_SQ_LIGHT   COLOR_YELLOW
#define MC_HI_AI      COLOR_RED      /* ultima mossa dell'AI */
#define MC_HI_FROM    COLOR_PURPLE   /* partenza / ultima mossa umana */
#define MC_CURSOR     COLOR_CYAN     /* cursore joystick / editor */

static u8 board_shade(u8 light)
{
    if (mcMode) return light ? MC_SQ_LIGHT : MC_SQ_DARK;
    return light ? COLOR_GRAY3 : COLOR_GRAY1;
}

/* un byte hires (campo a bit 1, corpo a bit 0) -> byte multicolor: la
   coppia 11 resta color RAM, la coppia 00 diventa il corpo (body:
   0x55 = 01 bianchi, 0xAA = 10 neri), la coppia mista diventa edge
   (0x00 = contorno nero per i neri, invisibile sul corpo nero; per i
   bianchi 0x55, cosi' il pezzo resta tutto bianco senza profilo nero).
   body/edge hanno le due bit di ogni coppia uguali, quindi & mask e'
   gia' la coppia allineata. */
static u8 mc_byte(u8 h, u8 body, u8 edge)
{
    u8 out = 0, m = 0xC0, i, pair;

    for (i = 0; i < 4; i++) {
        pair = (u8)(h & m);
        if (pair == 0)       pair = (u8)(body & m);
        else if (pair != m)  pair = (u8)(edge & m);
        out |= pair;
        m >>= 2;
    }
    return out;
}

/* prepara i glifi dei pezzi nel charset (glyph 64-171). Sorgente e' la
 * copia pristine dei glifi hires a $0400 (vedi main): gli MC si
 * convertono al volo dall'arte SOLIDA dei glifi neri (64-117), neri con
 * corpo $D023 e bianchi pieni con corpo $D022, entrambi sulla
 * scacchiera visibile (coppia 11 = color RAM). Non si puo' leggere dal
 * charset stesso: il pass nero lo riscrive, e il pass bianco convertirebbe
 * i byte gia' convertiti (corpo nero con bordo bianco). */
static void pieces_load(void)
{
    const u8 *src = (const u8 *)0x0400;
    u8 *dst = (u8 *)(CHR_BASE + 64 * 8);
    u8 g, b, body, edge;

    if (!mcMode) {
        memcpy(dst, src, 108 * 8);
        return;
    }
    for (g = 0; g < 108; g++) {
        const u8 *s = (g < 54) ? src + g * 8 : src + (g - 54) * 8;

        /* prima i neri, poi i bianchi: i bianchi non hanno contorno */
        body = (g >= 54) ? 0x55 : 0xAA;
        edge = (g >= 54) ? 0x55 : 0x00;
        for (b = 0; b < 8; b++)
            dst[g * 8 + b] = mc_byte(s[b], body, edge);
    }
}

/* applica lo stile corrente: glifi dei pezzi + bit MCM del VIC */
static void style_apply(void)
{
    pieces_load();
    if (mcMode) {
        POKE(0xD022, MC_BODY_WHITE);
        POKE(0xD023, MC_BODY_BLACK);
        POKE(0xD016, (u8)(PEEK(0xD016) | 0x10));
    } else {
        POKE(0xD016, (u8)(PEEK(0xD016) & (u8)~0x10));
    }
}

/* ================================================================== */
/* i glyph dei pezzi sono nell'immagine charset_img.h (segmento CHARDAT) */
/* ------------------------------------------------------------------ */
/* output testi (POKE diretto: conio scrive sempre a $0400)            */
/* ------------------------------------------------------------------ */

static u8 to_screen(char c)
{
    if (c >= 'A' && c <= 'Z') return (u8)(c - 'A' + 1);
    if (c >= 'a' && c <= 'z') return (u8)(c - 'a' + 1);
    if (c >= '0' && c <= '9') return (u8)(c - '0' + 0x30);
    switch (c) {
        case ' ': return 0x20;
        case ':': return 0x3A;
        case '-': return 0x2D;
        case '+': return 0x2B;   /* segno del bilancio "bal +n/-n" */
        case '>': return 0x3E;   /* freccia destra (menu AI, offerte) */
        case '.': return 0x2E;
        case ',': return 0x2C;
        case '/': return 0x2F;
        case '!': return 0x21;
        case '(': return 0x28;
        case ')': return 0x29;
        case '?': return 0x3F;
        case '=': return 0x1F;   /* '=' del pannello e delle SAN "e8=Q" */
        case '\'': return 0x27;  /* apostrofo: "DON'S GAMBIT" nei credits */
        default:  return 0x20;
    }
}

static void scr_put(u8 x, u8 y, u8 code, u8 color)
{
    u16 o = (u16)(y * 40 + x);
    POKE((u16)(SCR_BASE + o), code);
    /* con MCM attivo i colori >= 8 rendono la cella multicolor: i testi
       restano hires usando solo i colori 0-7 */
    POKE((u16)(COL_BASE + o), mcMode ? (u8)(color & 7) : color);
}

static void scr_puts(u8 x, u8 y, const char *s, u8 color)
{
    while (*s) {
        scr_put(x, y, to_screen(*s), color);
        x++;
        s++;
    }
}

static void scr_blank(u8 x, u8 y, u8 n, u8 color)
{
    while (n--) scr_put(x++, y, 0x20, color);
}

/* effetto sonoro SID: f = frequency word, w = forma d'onda (senza gate) */
static void sid_wait(u8 j)
{
    u32 t = (u32)clock() + j;
    while ((u32)clock() < t) {}
}

/* nota singola: f = word di frequenza, wave = forma d'onda SENZA il bit
   di gate (0x01), jfy = jiffy di gate. Sustain pieno e release breve:
   suono pieno che sfuma invece di troncarsi di netto. */
static void sid_note(u16 f, u8 wave, u8 jfy)
{
    POKE(0xD418, 0x0F);            /* volume massimo */
    POKE(0xD405, 0x00);            /* attacco immediato */
    POKE(0xD406, 0xF3);            /* sustain 15, release breve */
    POKE(0xD402, 0x00);            /* pulse width 50% (solo onda impulso) */
    POKE(0xD403, 0x08);
    POKE(0xD400, (u8)(f & 0xFF));
    POKE(0xD401, (u8)(f >> 8));
    POKE(0xD404, (u8)(wave | 0x01));  /* gate on */
    sid_wait(jfy);
    POKE(0xD404, wave);            /* gate off */
}

/* "tock" di mossa: tick alto; sulle catture un tonfo piu' grave */
static void sfx_move(u8 capture)
{
    if (capture) {
        sid_note(0x218A, 0x10, 8);     /* triangle C5 */
        sid_note(0x0862, 0x10, 10);    /* triangle C3: tonfo */
    } else {
        sid_note(0x4313, 0x10, 6);     /* triangle C6: tick */
    }
}

/* errore: due tonfi gravi in onda quadra */
static void sfx_error(void)
{
    sid_note(0x070D, 0x40, 7);
    sid_wait(2);
    sid_note(0x070D, 0x40, 7);
}

/* scacco: doppio beep acuto */
static void sfx_check(void)
{
    sid_note(0x2A41, 0x40, 5);
    sid_wait(2);
    sid_note(0x2A41, 0x40, 5);
}

/* fine partita: tre note discendenti */
static void sfx_gameover(void)
{
    sid_note(0x218A, 0x10, 10);
    sid_note(0x1920, 0x10, 10);
    sid_note(0x10C5, 0x10, 14);
}

/* tick breve dello scorrimento del menu (cursore su/giu') */
static void sfx_menu(void)
{
    sid_note(0x4313, 0x10, 3);
}

static void scr_clear(void)
{
    u16 i;
    for (i = 0; i < 1000; i++) {
        POKE((u16)(SCR_BASE + i), 0x20);
        POKE((u16)(COL_BASE + i), COLOR_WHITE);
    }
}

/* cursore dei menu: freccia sul glyph '<' (0x3C, mai usato dai testi) */
#define CURSOR_CHR 0x3C
#define COL_KEY    COLOR_LIGHTGREEN

/* cursore e '=' sono nell'immagine charset_img.h (segmento CHARDAT) */

/* ------------------------------------------------------------------ */
/* timer: cronometri per giocatore                                     */
/* ------------------------------------------------------------------ */

/* Cronometri basati sui jiffy del CIA1 (clock() di cc65: l'IRQ di CIA1
 * Timer A conta a 50 Hz PAL / 60 Hz NTSC). I registri TOD restano cosi'
 * fuori dal gioco: la loro semantica di avvio/stop e' delicata (scrivere
 * le ORE ferma il conteggio, solo i DECIMI lo ripristinano) e il formato
 * 12 ore rende ambigua la lettura dell'ora 0. Il flag KERNAL a $02A6
 * distingue PAL da NTSC. Il tempo di ciascun giocatore e' la somma dei
 * segmenti chiusi + il segmento corrente. */
#define SEG_PLAYER 0
#define SEG_AI     1

static u8  jHz;                      /* jiffy al secondo (50 PAL, 60 NTSC) */

static u32 seg_secs(u32 now)
{
    return (now - segT0) / jHz;
}

static u32 player_secs(void)
{
    return plSec + (segWho == SEG_PLAYER ? seg_secs((u32)clock()) : 0UL);
}

static u32 ai_secs(void)
{
    return aiSec + (segWho == SEG_AI ? seg_secs((u32)clock()) : 0UL);
}

/* chiude il segmento corrente (se diverso) e apre quello di who */
static void seg_open(u8 who)
{
    u32 now = (u32)clock();

    if (segWho == who) return;
    if (segWho == SEG_PLAYER) plSec += seg_secs(now);
    else                      aiSec += seg_secs(now);
    segWho = who;
    segT0 = now;
}

/* azzera entrambi i cronometri (nuova partita) */
static void timers_reset(void)
{
    jHz = PEEK(0x02A6) ? 50 : 60;    /* flag PAL/NTSC del KERNAL */
    plSec = aiSec = 0;
    segWho = SEG_PLAYER;
    segT0 = (u32)clock();
    lastShown = 0xFFFFFFFFUL;
}

/* m:ss da secondi */
static void scr_time(u8 x, u8 y, u32 s, u8 color)
{
    unsigned int m = (unsigned int)((s / 60UL) % 100);
    char b[6];
    u8 i = 0;

    if (m >= 10) b[i++] = (char)('0' + m / 10);
    b[i++] = (char)('0' + (m % 10));
    b[i++] = ':';
    b[i++] = (char)('0' + ((s % 60UL) / 10UL));
    b[i++] = (char)('0' + (s % 10UL));
    b[i] = 0;
    scr_blank(x, y, 6, COLOR_BLACK);
    scr_puts(x, y, b, color);
}

/* ridisegna i cronometri solo quando cambia il secondo (chiamata nel
 * ciclo di attesa della mossa: i tempi corrono anche mentre si pensa) */
static void tick_clocks(void)
{
    u32 p = player_secs();

    if (p == lastShown) return;
    lastShown = p;
    scr_time(4, TIME_YOU_ROW, p, COLOR_WHITE);
    scr_time(4, TIME_AI_ROW, ai_secs(), COLOR_WHITE);
}

/* ------------------------------------------------------------------ */
/* scacchiera                                                         */
/* ------------------------------------------------------------------ */

/* codice schermo della cella (cr,cc) della casa 3x3; 0xE0 = blocco casa.
   Design "Don's Gambit": il campo della casa e' a bit 1 (colorato dalla
   color RAM con il colore della casa: la scacchiera resta visibile
   attorno ai pezzi); i corpi sono scavati a bit 0 e prendono $D021
   (nero): neri solidi da 0x40, bianchi a contorno da 0x76 */
static u8 piece_code(u8 p, u8 cr, u8 cc)
{
    u8 base;

    if (!p) return 0xE0;                     /* casa vuota: tutto blocco */

    base = (PC(p) == BLACK) ? 64 : 118;

    return (u8)(base + (u8)((PT(p) - 1) * 9) + (u8)(cr * 3 + cc));
}

/* colore della casa: giallo (viola in MC) = selezione o destinazione
   dell'ultima mossa, cyan (ciano in MC) = cursore joystick
   (l'evidenziazione vince su tutto); altrimenti la scacchiera a basso
   contrasto per OGNI cella:
   il campo dei glyph (bit 1 / coppia 11) prende il colore della casa,
   quindi l'alternanza si vede anche attorno ai pezzi; i corpi prendono
   $D021 (hires) o $D022/$D023 (multicolor) */
static u8 square_color(u8 sq)
{
    /* ultima mossa: giallo/viola se l'ha fatta l'umano (o l'AI1 in AI
       vs AI), rosa/rosso se l'ha fatta l'AI (o l'AI2) */
    if (sq == h2) {
        u8 ai = mcMode ? MC_HI_AI : COLOR_LIGHTRED;
        u8 hu = mcMode ? MC_HI_FROM : COLOR_YELLOW;
        if (aiVsAi) return (lastMover == WHITE) ? hu : ai;
        return (lastMover == human) ? hu : ai;
    }
    if (sq == joyFrom) return mcMode ? MC_HI_FROM : COLOR_YELLOW;
    if (sq == joyCursor) return mcMode ? MC_CURSOR : COLOR_CYAN;
    /* a1 scura: (traversa+colonna) pari -> scura, dispari -> chiara */
    return board_shade((u8)(((sq >> 4) + (sq & 7)) & 1));
}

/* disegna una casa 3x3: campo colorato con il colore della casa
   (scacchiera visibile anche sotto i pezzi), corpi scavati in $D021 */
static void draw_square(u8 sq)
{
    u8 r, f, x, y, cr, cc, p, col, code;
    u16 sbase;

    p = board[sq];
    if (emptyBoard) p = 0;
    col = square_color(sq);
    if (mcMode) col = (u8)((col & 7) | 8);   /* bit 3 = cella multicolor */
    r = flip ? (u8)(sq >> 4) : (u8)(7 - (sq >> 4));
    f = flip ? (u8)(7 - (sq & 7)) : (u8)(sq & 7);
    x = (u8)(BOARD_X + 3 * f);
    y = (u8)(BOARD_Y + 3 * r);
    sbase = (u16)(SCR_BASE + y * 40 + x);

    for (cr = 0; cr < 3; cr++) {
        for (cc = 0; cc < 3; cc++) {
            code = piece_code(p, cr, cc);
            POKE((u16)(sbase + cr * 40 + cc), code);
            POKE((u16)(sbase - SCR_BASE + COL_BASE + cr * 40 + cc), col);
        }
    }
}

static void draw_board(void)
{
    u8 r, f, rank, file, sq;

    scr_clear();
    scr_puts(0, 0, "CHESS 2026", COLOR_WHITE);

    /* etichette colonne in alto (nel menu la scacchiera e' vuota) */
    if (!emptyBoard)
        for (f = 0; f < 8; f++) {
            scr_put((u8)(BOARD_X + 3 * f + 1), FILE_ROW,
                    to_screen((char)('a' + (flip ? (7 - f) : f))), COLOR_WHITE);
        }

    for (r = 0; r < 8; r++) {
        rank = flip ? r : (u8)(7 - r);
        if (!emptyBoard)
            scr_put(RANK_COL_R, (u8)(BOARD_Y + 3 * r + 1),
                    to_screen((char)('1' + rank)), COLOR_WHITE);
        for (f = 0; f < 8; f++) {
            file = flip ? (u8)(7 - f) : f;
            sq = (u8)((rank << 4) | file);
            draw_square(sq);
        }
    }
}

/* ridisegna la casa sq con l'evidenziazione corrente */
static void paint_sq(u8 sq)
{
    if (sq == 0xFF) return;
    draw_square(sq);
}

/* ------------------------------------------------------------------ */
/* notazione algebrica internazionale (SAN) + cronologia mosse         */
/* ------------------------------------------------------------------ */

/* SAN della mossa m (posizione PRIMA di applicarla): pezzo, cattura,
 * disambiguazione (sulle mosse legali), arrocco, promozione. Il suffisso
 * +/# lo aggiunge apply_move sulla posizione risultante. buf >= 8 byte
 * (il massimo e' "Qh4xe1#"). La lista dei legali sta sullo stack
 * software: qui non c'e' ricerca in corso. */
static void san_of(u16 m, char *buf)
{
    u16 lst[MAXMOVES];
    u8 from = M_FROM(m), to = M_TO(m), pr = M_PROMO(m);
    u8 p = board[from], pt = PT(p);
    u8 isEp = (u8)(pt == PAWN && epSq >= 0 && to == (u8)epSq &&
                   (to & 7) != (from & 7));
    u8 capture = (u8)(board[to] || isEp);
    u8 n, i, pos = 0;

    if (pt == KING && ((u8)(to - from) == 2 || (u8)(from - to) == 2)) {
        buf[pos++] = 'O'; buf[pos++] = '-'; buf[pos++] = 'O';
        if (to < from) { buf[pos++] = '-'; buf[pos++] = 'O'; }
    } else {
        if (pt != PAWN) {
            u8 fSame = 0, rSame = 0, amb = 0;
            buf[pos++] = " PNBRQK"[pt];
            n = legal_moves(lst);
            for (i = 0; i < n; i++) {
                u8 o = M_FROM(lst[i]);
                if (M_TO(lst[i]) == to && o != from && PT(board[o]) == pt) {
                    amb = 1;
                    if ((o & 7) == (from & 7)) fSame = 1;
                    if ((o >> 4) == (from >> 4)) rSame = 1;
                }
            }
            if (amb) {
                if (!fSame) buf[pos++] = (char)('a' + (from & 7));
                else if (!rSame) buf[pos++] = (char)('1' + (from >> 4));
                else {
                    buf[pos++] = (char)('a' + (from & 7));
                    buf[pos++] = (char)('1' + (from >> 4));
                }
            }
            if (capture) buf[pos++] = 'x';
        } else if (capture) {
            buf[pos++] = (char)('a' + (from & 7));
            buf[pos++] = 'x';
        }
        buf[pos++] = (char)('a' + (to & 7));
        buf[pos++] = (char)('1' + (to >> 4));
        if (pt == PAWN && (to >= 112 || to < 16)) {
            buf[pos++] = '=';
            buf[pos++] = "NBRQ"[pr];
        }
    }
    buf[pos] = 0;
}

static u16 xrd16(u8 i)
{
    u16 a = (u16)(0x8D80 + i * 2);
    return (u16)(PEEK(a) | ((u16)PEEK((u16)(a + 1)) << 8));
}

static void xwr16(u8 i, u16 v)
{
    u16 a = (u16)(0x8D80 + i * 2);
    POKE(a, (u8)(v & 0xFF));
    POKE((u16)(a + 1), (u8)(v >> 8));
}

/* le stringhe SAN stanno nella coda libera del charset ($8D80 + 44 +
 * i*9): i glyph dei pezzi arrivano al massimo a 171 e il blocco casa e'
 * a 0xE0, quindi la finestra glyph 176-207 resta libera (44 + 22*9 = 242
 * byte sui 256 disponibili) */
static u8 *hist_san_ptr(u8 i)
{
    return (u8 *)(u16)(0x8D80 + HIST_MAX * 2 + i * 9);
}

/* inserisce nella finestra di display (ultime HIST_MAX semimosse) */
static void win_push(u16 m, const char *san)
{
    u8 i;
    if (histN == HIST_MAX) {
        for (i = 0; i < HIST_MAX - 2; i++) {
            xwr16(i, xrd16((u8)(i + 2)));
            memcpy(hist_san_ptr(i), hist_san_ptr((u8)(i + 2)), 9);
        }
        histN = (u8)(HIST_MAX - 2);
        histBase = (u16)(histBase + 2);
    }
    xwr16(histN, m);
    /* 9 byte: SAN (max 8 caratteri) + NUL */
    memcpy(hist_san_ptr(histN), san, 9);
    histN++;
}

/* storico completo (per l'undo): oltre HIST_LEN semimosse l'undo copre
 * solo le ultime HIST_LEN (partite oltre 128 mosse: caso teorico) */
static void hist_push(u16 m, const char *san)
{
    if (histLen < HIST_LEN) gameHist[histLen++] = m;
    win_push(m, san);
}

/* elenco mosse: coppie SAN "12.Nf3 Nc6", colonna bianco a sinistra e
 * nero a destra, scorre sulle ultime HIST_ROWS coppie */
static void show_history(void)
{
    char line[8];
    char rb[7];
    u16 last, first, pn, ai;
    u8 row, pos, num, k;

    scr_puts(0, HIST_HEAD, "MOVES u:undo", COLOR_WHITE);
    scr_puts(0, HIST_COLROW, "WHITE", COLOR_WHITE);
    scr_puts(7, HIST_COLROW, "BLACK", COLOR_WHITE);
    for (row = 0; row < HIST_ROWS; row++)
        scr_blank(0, HIST_ROW + row, PANEL_W, COLOR_BLACK);
    if (!histN) return;

    last = (u16)((histBase + histN - 1) >> 1);
    first = (u16)(last + 1 > HIST_ROWS ? last + 1 - HIST_ROWS : 0);

    for (pn = first; pn <= last; pn++) {
        row = (u8)(pn - first);
        pos = 0;
        num = (u8)(pn + 1);
        if (num >= 100) line[pos++] = (char)('0' + num / 100);
        if (num >= 10)  line[pos++] = (char)('0' + (num / 10) % 10);
        line[pos++] = (char)('0' + num % 10);
        line[pos++] = '.';
        ai = (u16)(pn << 1);
        if (ai >= histBase && ai < (u16)(histBase + histN)) {
            u8 *s = hist_san_ptr((u8)(ai - histBase));
            for (k = 0; pos < 7 && s[k]; k++) line[pos++] = (char)s[k];
        }
        line[pos] = 0;
        scr_puts(0, HIST_ROW + row, line, COLOR_WHITE);
        ai++;
        if (ai >= histBase && ai < (u16)(histBase + histN)) {
            u8 *s = hist_san_ptr((u8)(ai - histBase));
            for (k = 0; k < 6 && s[k]; k++) rb[k] = (char)s[k];
            rb[k] = 0;
            scr_puts(7, HIST_ROW + row, rb, COLOR_WHITE);
        }
    }
}

/* applica una mossa e ridisegna solo le case toccate (niente draw_board).
   Arrocco ed en passant muovono piu' di un pezzo: lì si ridisegna tutto. */
static void apply_move(u16 m)
{
    u8 from = M_FROM(m);
    u8 to = M_TO(m);
    u8 t = PT(board[from]);
    u8 oh2 = h2;
    u8 capture = (u8)(board[to] ||
                 (t == PAWN && (u8)(to & 7) != (u8)(from & 7) && !board[to]));
    u8 rookFrom = 0xFF, rookTo = 0xFF, epCapSq = 0xFF;
    char san[10];              /* SAN max 8 caratteri + '+' + NUL */

    /* arrocco: case della torre; presa al passo: casa del pedone catturato
       (calcolate PRIMA di commit_move, che cambia board[]) */
    if (t == KING && ((u8)(to - from) == 2 || (u8)(from - to) == 2)) {
        if ((to & 7) == 6) {
            rookFrom = (u8)((to & 0x78) | 7);
            rookTo   = (u8)((to & 0x78) | 5);
        } else {
            rookFrom = (u8)(to & 0x78);
            rookTo   = (u8)((to & 0x78) | 3);
        }
    } else if (t == PAWN && !board[to] && (u8)(to & 7) != (u8)(from & 7)) {
        epCapSq = (u8)(to + (PC(board[from]) == WHITE ? -16 : 16));
    }

    san_of(m, san);
    commit_move(m);
    /* suffisso + / # sulla posizione risultante */
    if (in_check()) {
        u8 l = (u8)strlen(san);
        san[l] = (u8)(has_legal_moves() ? '+' : '#');
        san[l + 1] = 0;
    }
    hist_push(m, san);
    h1 = from;
    h2 = to;
    lastMover = PC(board[to]);
    joyFrom = 0xFF;
    joyCursor = 0xFF;
    sfx_move(capture);         /* "tock" di mossa, come chessui */

    /* ridisegno incrementale: niente draw_board() neppure per arrocco e
       presa al passo, basta ridisegnare le case toccate */
    if (oh2 != 0xFF) draw_square(oh2);
    draw_square(from);
    draw_square(to);
    if (rookFrom != 0xFF) {
        draw_square(rookFrom);
        draw_square(rookTo);
    }
    if (epCapSq != 0xFF) draw_square(epCapSq);
}

/* parametri di ricerca per livello (0 easy .. 3 strong): la forza la
   decide la profondita' fissa, non il tempo; thinkSeconds e' solo un
   tettuccio di sicurezza per non bloccare la macchina sui livelli alti
   (se scatta, think() ripiega sull'ultima profondita' completata).
   La richiesta va oltre le 12 ply di moveBuf/scoreBuf (720 byte a ply
   in XSEG, regione quasi piena): il clamp a MAXPLY-2 tiene l'orizzonte
   dentro il budget di ply e lascia alla quiescenza almeno un ply di
   catture, senza cui le foglie sarebbero piu' deboli di una ricerca
   meno profonda. Tabelle in RODATA al posto dello switch: CODE e' il
   segmento pieno */
static const u8 lvDepth[4] = { 2, 8, 12, 16 };
static const u8 lvQmax[4]  = { 0, 2, 4, 6 };
static const u8 lvTsec[4]  = { 0, 8, 20, 90 };

static void set_level(u8 l)
{
    l = (u8)(l & 3);
    depth = lvDepth[l];
    nodeLimit = 0;
    quiesceMax = lvQmax[l];
    thinkSeconds = lvTsec[l];
    if (depth > (u8)(MAXPLY - 2)) depth = (u8)(MAXPLY - 2);
}

/* scratch del bilancio materiale in XSEG (non azzerato: show_material
   lo riempie sempre prima di usarlo). Variabili statiche e non locali:
   cc65 mette le locali sullo stack software e ogni accesso costa molto
   codice, qui non serve rientranza. */
#pragma bss-name(push, "XSEG")
static u8  matRem[2][7];     /* pezzi rimasti per colore/tipo */
static char matBuf[13];
static u16 matTot[2];        /* materiale totale per colore (u16: anche
                                posizioni custom con molte donne) */
static u8  matSq, matSide, matT, matN, matX, matK;
static s8  matD;             /* pini - matRem: negativo dopo promozioni */
static s16 matBal;           /* saldo firmato (punto di vista riga sup.) */
static u16 matAbs;
#pragma bss-name(pop)

/* bilancio materiale (righe 4-6 del pannello): per ogni lato le lettere
   dei pezzi catturati (P N B R Q); sotto, "bal" con il saldo in punti
   (P=1, N/B=3, R=5, Q=9) della riga superiore (YOU/AI1). Le etichette
   seguono i cronometri. */
static void show_material(void)
{
    /* indicizzate per PT (1..6): matRem conta per tipo pezzo, senza lo
       sfasamento che saltava i pedoni (PT=1) e misurava i pedoni come
       cavalli ecc. */
    static const char pch[7] = { 0, 'P', 'N', 'B', 'R', 'Q', 0 };
    static const u8  pval[7] = { 0, 1, 3, 3, 5, 9, 0 };
    static const u8  pini[7] = { 0, 8, 2, 2, 2, 1, 0 };
    u8 colTop, colBot, p;

    memset(matRem, 0, sizeof matRem);
    matTot[0] = matTot[1] = 0;
    for (matSq = 0; matSq < 128; matSq++) {
        if (matSq & 0x88) { matSq += 7; continue; }
        p = board[matSq];
        if (p) {
            matRem[PC(p)][PT(p)]++;
            matTot[PC(p)] = (u16)(matTot[PC(p)] + pval[PT(p)]);
        }
    }

    colTop = aiVsAi ? WHITE : human;
    colBot = (u8)(1 - colTop);

    for (matSide = 0; matSide < 2; matSide++) {
        const char *lab;
        u8 capCol;
        if (matSide) { lab = aiVsAi ? "AI2" : "AI"; capCol = colTop; }
        else         { lab = aiVsAi ? "AI1" : "YOU"; capCol = colBot; }
        matX = 0;
        while ((matBuf[matX] = lab[matX]) != 0) matX++;
        matBuf[matX++] = ':';
        for (matT = 1; matT <= 5; matT++) {
            matD = (s8)(pini[matT] - matRem[capCol][matT]);
            matN = matD > 0 ? (u8)matD : 0;
            for (matK = 0; matK < matN && matX < 12; matK++)
                matBuf[matX++] = pch[matT];
        }
        while (matX < 12) matBuf[matX++] = ' ';   /* pad, niente scr_blank */
        matBuf[matX] = 0;
        scr_puts(0, (u8)(MAT_YOU_ROW + matSide), matBuf,
                 matSide ? COLOR_LIGHTRED : COLOR_YELLOW);
    }

    /* saldo firmato dalla prospettiva della riga superiore (YOU/AI1),
       calcolato sul materiale totale (le promozioni contano): sempre col
       segno, es "bal +1" / "bal -3" (avanti l'inferiore); pad a larghezza
       fissa per coprire le cifre della lettura prima */
    matBal = (s16)(colTop == WHITE ? (s16)(matTot[0] - matTot[1])
                                   : (s16)(matTot[1] - matTot[0]));
    matBuf[0] = 'b'; matBuf[1] = 'a'; matBuf[2] = 'l'; matBuf[3] = ' ';
    matX = 4;
    if (matBal < 0)      { matBuf[matX++] = '-'; matAbs = (u16)(-matBal); }
    else if (matBal > 0) { matBuf[matX++] = '+'; matAbs = (u16)matBal; }
    else                   matAbs = 0;
    if (matAbs >= 100) matBuf[matX++] = (char)('0' + matAbs / 100);
    if (matAbs >= 10)  matBuf[matX++] = (char)('0' + (matAbs / 10) % 10);
    matBuf[matX++] = (char)('0' + matAbs % 10);
    while (matX < 9) matBuf[matX++] = ' ';
    matBuf[matX] = 0;
    scr_puts(0, MAT_BAL_ROW, matBuf, COLOR_WHITE);
}

static void show_status(void)
{
    scr_puts(0, TIME_YOU_ROW, aiVsAi ? "AI1" : "YOU", COLOR_WHITE);
    scr_time(4, TIME_YOU_ROW, player_secs(), COLOR_WHITE);
    scr_puts(0, TIME_AI_ROW, aiVsAi ? "AI2" : "AI", COLOR_WHITE);
    scr_time(4, TIME_AI_ROW, ai_secs(), COLOR_WHITE);
    lastShown = player_secs();

    show_material();

    show_history();
}

/* ------------------------------------------------------------------ */
/* schermata iniziale grafica                                          */
/* ------------------------------------------------------------------ */

/* casa 3x3 generica (stessa tecnica della scacchiera): pezzo "scavato"
   nel blocco colorato; p = 0 per la casa vuota */
static void title_square(u8 x, u8 y, u8 p, u8 col)
{
    u8 cr, cc, code;
    u16 sbase = (u16)(SCR_BASE + y * 40 + x);

    if (mcMode) col = (u8)((col & 7) | 8);   /* bit 3 = cella multicolor */

    for (cr = 0; cr < 3; cr++) {
        for (cc = 0; cc < 3; cc++) {
            code = piece_code(p, cr, cc);
            POKE((u16)(sbase + cr * 40 + cc), code);
            POKE((u16)(COL_BASE + y * 40 + x + cr * 40 + cc), col);
        }
    }
}

/* schermata iniziale: i due eserciti fronteggiati, disegnati con i
   glyph "Don's Gambit" del gioco; un tasto qualsiasi porta al menu */
static void title_screen(void)
{
    static const u8 backrank[8] = { 3, 1, 2, 4, 5, 2, 1, 3 };  /* t n b q k b n t */
    u8 f, r;
    u8 x = 8;

    scr_clear();
    scr_puts(15, 2, "CHESS 2026", COLOR_YELLOW);

    /* bianchi in alto: back rank (righe 6-8) e pedoni (9-11); il campo
       della casa prende il colore della scacchiera */
    for (r = 0; r < 2; r++) {
        for (f = 0; f < 8; f++) {
            u8 p = (r == 0) ? MAKE_PIECE((u8)(backrank[f] + 1), WHITE)
                            : MAKE_PIECE(PAWN, WHITE);
            title_square((u8)(x + 3 * f), (u8)(6 + 3 * r), p,
                         board_shade((u8)((f + r) & 1)));
        }
    }

    /* neri in basso, pedoni verso il centro (15-17) e back rank (18-20) */
    for (r = 0; r < 2; r++) {
        for (f = 0; f < 8; f++) {
            u8 p = (r == 0) ? MAKE_PIECE(PAWN, BLACK)
                            : MAKE_PIECE((u8)(backrank[f] + 1), BLACK);
            title_square((u8)(x + 3 * f), (u8)(15 + 3 * r), p,
                         board_shade((u8)((f + r) & 1)));
        }
    }

    /* breve fanfara ascendente */
    sid_note(0x10C5, 0x10, 8);
    sid_note(0x1920, 0x10, 8);
    sid_note(0x218A, 0x10, 14);

    scr_puts(13, 24, "PRESS ANY KEY", COLOR_WHITE);
    cgetc();
}

/* credits: testo a tutto schermo (la scacchiera e' vuota nel menu);
   al ritorno il menu si ridisegna per intero */
static void credits_screen(void)
{
    scr_clear();
    scr_puts(16, 2, "CREDITS", COLOR_YELLOW);
    scr_puts(2, 5, "IDEA", COLOR_WHITE);
    scr_puts(2, 6, "M.ANGELINI", COLOR_LIGHTGREEN);
    scr_puts(2, 9, "CODE", COLOR_WHITE);
    scr_puts(2, 10, "GLM 5.3 FLASH", COLOR_LIGHTGREEN);
    scr_puts(2, 11, "DEEPSEEK 4.1 FLASH", COLOR_LIGHTGREEN);
    scr_puts(2, 12, "SONNET 5.5", COLOR_LIGHTGREEN);
    scr_puts(2, 15, "GRAPHICS", COLOR_WHITE);
    scr_puts(2, 16, "DON'S GAMBIT CHESS", COLOR_LIGHTGREEN);
    scr_puts(12, 22, "PRESS ANY KEY", COLOR_WHITE);
    cgetc();
}

/* help: tasti utilizzabili e tipo di engine, tutto in inglese;
   un tasto qualsiasi torna al menu */
static void help_screen(void)
{
    scr_clear();
    scr_puts(18, 2, "HELP", COLOR_YELLOW);

    scr_puts(2, 4, "KEYS", COLOR_WHITE);
    scr_puts(2, 5, "E2E4+RETURN : MOVE", COLOR_LIGHTGREEN);
    scr_puts(2, 6, "JOYSTICK+FR : SELECT", COLOR_LIGHTGREEN);
    scr_puts(2, 7, "U           : UNDO", COLOR_LIGHTGREEN);
    scr_puts(2, 8, "Q           : MENU", COLOR_LIGHTGREEN);

    scr_puts(2, 10, "MODES", COLOR_WHITE);
    scr_puts(2, 11, "HUMAN VS AI : PICK COLOR", COLOR_LIGHTGREEN);
    scr_puts(2, 12, "AI VS AI    : TWO LEVELS", COLOR_LIGHTGREEN);
    scr_puts(2, 13, "CUSTOM      : SET POSITION", COLOR_LIGHTGREEN);

    scr_puts(2, 15, "ENGINE", COLOR_WHITE);
    scr_puts(2, 16, "ALPHA-BETA + PVS", COLOR_LIGHTGREEN);
    scr_puts(2, 17, "NULL MOVE, CHECK EXT", COLOR_LIGHTGREEN);
    scr_puts(2, 18, "KILLER + HISTORY", COLOR_LIGHTGREEN);
    scr_puts(2, 19, "QUIESCENCE, DEPTH 1-8", COLOR_LIGHTGREEN);
    scr_puts(2, 20, "EASY MEDIUM HARD STRONG", COLOR_LIGHTGREEN);

    scr_puts(13, 22, "PRESS ANY KEY", COLOR_WHITE);
    cgetc();
}

/* ------------------------------------------------------------------ */
/* joystick                                                            */
/* ------------------------------------------------------------------ */

#define JB_UP    0x01
#define JB_DOWN  0x02
#define JB_LEFT  0x04
#define JB_RIGHT 0x08
#define JB_FIRE  0x10

static u8 joy_read_raw(void)
{
    u8 p2 = (u8)((PEEK(0xDC00) ^ 0x1F) & 0x1F);
    u8 p1 = (u8)((PEEK(0xDC01) ^ 0x1F) & 0x1F);
    return p2 ? p2 : p1;   /* 1 = premuto */
}

static u8 joy_poll(void)
{
    static u8 lastRaw = 0xFF;
    static u8 stable = 0;
    static u8 prev = 0;
    static u8 cnt = 0;
    static u32 lastTick = 0;
    u32 now = (u32)clock();
    u8 raw;

    if (now == lastTick) return 0;
    lastTick = now;

    raw = joy_read_raw();
    if (raw == lastRaw) {
        if (cnt < 2) {
            cnt++;
            if (cnt == 2) stable = raw;
        }
    } else {
        lastRaw = raw;
        cnt = 0;
    }

    raw = (u8)(stable & (stable ^ prev));
    prev = stable;
    return raw;
}

static u16 move_from_squares(u8 from, u8 to)
{
    char s[6];

    s[0] = (char)('a' + (from & 7));
    s[1] = (char)('1' + (from >> 4));
    s[2] = (char)('a' + (to & 7));
    s[3] = (char)('1' + (to >> 4));
    s[4] = 'q';
    s[5] = 0;
    return parse_move(s);
}

/* input della mossa umana: tastiera (e2e4) oppure joystick (cursore).
   Solo 'q' torna al menu (l'uscita dal programma, con il video matrix
   spostato, appariva come un soft reset: rimossa). */
static u16 get_human_move(void)
{
    char kb[16];
    u8 klen = 0;
    u8 r, f, sq, e;

    scr_blank(0, PROMPT_ROW, PANEL_W, COLOR_BLACK);
    scr_blank(0, MSG_ROW, PANEL_W, COLOR_BLACK);
    scr_puts(0, PROMPT_ROW, "move:", COLOR_WHITE);

    /* nessun cursore finche' non si muove il joystick: chi gioca da
       tastiera non vede quadrati cyan sparsi sulla scacchiera */
    joyCursor = 0xFF;
    joyFrom = 0xFF;

    for (;;) {
        if (kbhit()) {
            int c = cgetc();
            /* un tasto qualsiasi nasconde il cursore joystick
               (paint_sq ignora 0xFF) */
            paint_sq(joyCursor);
            joyCursor = 0xFF;
            if (klen == 0 && (c == 'u' || c == 'U')) return UNDO_REQ;
            if (c == 'q' || c == 'Q') return MENU_REQ;   /* 'q': menu sempre */
            if (c == 13 || c == 10) {
                kb[klen] = 0;
                if (klen == 0) continue;
                {
                    u16 mv = parse_move(kb);
                    if (mv != MOVE_NONE) return mv;
                }
                scr_puts(0, MSG_ROW, "bad move", COLOR_LIGHTRED);
                sfx_error();
                klen = 0;
                continue;
            }
            if (c == 20 || c == 8) {
                if (klen) {
                    klen--;
                    scr_put((u8)(6 + klen), PROMPT_ROW, 0x20, COLOR_WHITE);
                }
                continue;
            }
            if (klen < 5) {
                scr_put((u8)(6 + klen), PROMPT_ROW, to_screen((char)c), COLOR_WHITE);
                kb[klen++] = (char)c;
            }
        } else {
            e = joy_poll();
            if (!e) { tick_clocks(); continue; }

            /* al primo movimento del joystick il cursore appare sul re */
            if (joyCursor == 0xFF)
                joyCursor = kingSq[side];
            paint_sq(joyCursor);
            r = (u8)(joyCursor >> 4);
            f = (u8)(joyCursor & 7);
            if ((e & JB_UP)    && (flip ? r > 0 : r < 7)) r = (u8)(r + (flip ? -1 : 1));
            if ((e & JB_DOWN)  && (flip ? r < 7 : r > 0)) r = (u8)(r + (flip ? 1 : -1));
            if ((e & JB_LEFT)  && (flip ? f < 7 : f > 0)) f = (u8)(f + (flip ? 1 : -1));
            if ((e & JB_RIGHT) && (flip ? f > 0 : f < 7)) f = (u8)(f + (flip ? -1 : 1));
            sq = (u8)((r << 4) | f);

            if (sq != joyCursor) {
                u8 old = joyCursor;
                joyCursor = sq;
                paint_sq(old);
                paint_sq(joyCursor);
            }

            if (e & JB_FIRE) {
                if (joyFrom == 0xFF) {
                    if (board[joyCursor] && PC(board[joyCursor]) == side) {
                        joyFrom = joyCursor;
                        paint_sq(joyFrom);
                    } else {
                        scr_puts(0, MSG_ROW, "not yours", COLOR_LIGHTRED);
                        sfx_error();
                    }
                } else {
                    u16 mv = move_from_squares(joyFrom, joyCursor);
                    if (mv != MOVE_NONE) return mv;
                    scr_puts(0, MSG_ROW, "bad move", COLOR_LIGHTRED);
                    sfx_error();
                    {
                        u8 oldFrom = joyFrom;
                        joyFrom = 0xFF;
                        if (board[joyCursor] && PC(board[joyCursor]) == side)
                            joyFrom = joyCursor;
                        if (oldFrom != joyCursor) paint_sq(oldFrom);
                        paint_sq(joyCursor);
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* menu principale a cursore (joystick o CRSR, fire/RETURN conferma)    */
/* ------------------------------------------------------------------ */

/* svuota il pannello sotto il titolo: niente residui */
static void menu_clear(void)
{
    u8 y;
    for (y = 2; y <= 24; y++)
        scr_blank(0, y, PANEL_W, COLOR_BLACK);
}

/* voce di menu: colonna 0 = cursore (freccia se selezionata, spazio
 * altrimenti); il testo e' troncato a PANEL_W, quindi non finisce mai
 * sulla scacchiera */
static void put_item(u8 y, u8 selected, const char *txt, u8 color)
{
    u8 x = 2;
    scr_put(0, y, selected ? CURSOR_CHR : 0x20, COL_KEY);
    while (*txt && x < PANEL_W) {
        scr_put(x, y, to_screen(*txt), color);
        x++;
        txt++;
    }
}

static const char *const lvName[4] = { "EASY", "MEDIUM", "HARD", "STRONG" };

/* le voci gia' scelte sono in giallo, la voce sotto il cursore ha la
 * freccia; su/giu' ricircolano sui 12 elementi (4 livelli, 2 colori,
 * PLAY, AI VS AI, CUSTOM, CREDITS, HELP, HIRES/MULTICOLOR) */
static void menu_draw(u8 cur)
{
    u8 i;
    for (i = 0; i < 4; i++)
        put_item((u8)(4 + i), (u8)(i == cur), lvName[i],
                 (u8)(level == i ? COLOR_YELLOW : COLOR_WHITE));
    put_item(11, (u8)(cur == 4), "WHITE",
             (u8)(human == WHITE ? COLOR_YELLOW : COLOR_WHITE));
    put_item(12, (u8)(cur == 5), "BLACK",
             (u8)(human == BLACK ? COLOR_YELLOW : COLOR_WHITE));
    put_item(15, (u8)(cur == 6), "PLAY", COLOR_WHITE);
    put_item(16, (u8)(cur == 7), "AI VS AI", COLOR_WHITE);
    put_item(17, (u8)(cur == 8), "CUSTOM", COLOR_WHITE);
    put_item(18, (u8)(cur == 9), "CREDITS", COLOR_WHITE);
    put_item(19, (u8)(cur == 10), "HELP", COLOR_WHITE);
    put_item(20, (u8)(cur == 11), mcMode ? "MULTICOLOR" : "HIRES", COLOR_WHITE);
}

/* intestazioni del pannello menu (menu_run e ritorno dai credits);
   una riga vuota tra l'ultima voce (HIRES/MULTICOLOR) e i tasti */
static void menu_headers(void)
{
    scr_puts(0, 2, "LEVEL", COLOR_WHITE);
    scr_puts(0, 9, "COLOR", COLOR_WHITE);
    scr_puts(0, 22, "JOY/CRSR FIRE", COLOR_WHITE);
    scr_puts(0, 23, "Q:MENU", COLOR_WHITE);
}

/* credits e help usano tutto lo schermo: al ritorno ridisegna il menu */
static void menu_redraw(u8 cur)
{
    emptyBoard = 1;
    draw_board();
    emptyBoard = 0;
    menu_headers();
    menu_draw(cur);
}

/* sottomenu AI VS AI: livello delle due AI; 1 = via, 0 = indietro */
static void ai_menu_draw(u8 cur)
{
    u8 i;
    for (i = 0; i < 4; i++) {
        put_item((u8)(6 + i), (u8)(i == cur), lvName[i],
                 (u8)(ai1Level == i ? COLOR_YELLOW : COLOR_WHITE));
        put_item((u8)(14 + i), (u8)(i + 4 == cur), lvName[i],
                 (u8)(ai2Level == i ? COLOR_YELLOW : COLOR_WHITE));
    }
    put_item(20, (u8)(cur == 8), "START", COLOR_WHITE);
}

static u8 ai_menu(void)
{
    u8 cur = 0;
    u8 e;

    scr_clear();
    scr_puts(16, 2, "AI VS AI", COLOR_YELLOW);
    scr_puts(2, 4, "AI 1 (WHITE)", COLOR_WHITE);
    scr_puts(2, 12, "AI 2 (BLACK)", COLOR_WHITE);
    ai_menu_draw(cur);
    scr_puts(0, 21, "JOY/CRSR FIRE", COLOR_WHITE);
    scr_puts(0, 22, "Q:BACK", COLOR_WHITE);

    for (;;) {
        if (kbhit()) {
            int c = cgetc();
            if (c == 'q' || c == 'Q') return 0;
            if (c == 0x11) e = JB_DOWN;          /* CRSR giu' */
            else if (c == 0x91) e = JB_UP;       /* CRSR su */
            else if (c == 13 || c == 10 || c == ' ') e = JB_FIRE;
            else continue;
        } else {
            e = joy_poll();
            if (!e) continue;
        }
        if (e & JB_FIRE) {
            if (cur < 4) ai1Level = cur;
            else if (cur < 8) ai2Level = (u8)(cur - 4);
            else return 1;
            sfx_move(0);
            ai_menu_draw(cur);
            continue;
        }
        cur = (e & JB_UP) ? (u8)((cur + 8) % 9) : (u8)((cur + 1) % 9);
        sfx_menu();
        ai_menu_draw(cur);
    }
}

/* sottomenu di avvio dalla posizione custom: 0 = indietro,
 * 1 = human vs ai, 2 = ai vs ai */
static u8 start_menu(void)
{
    u8 cur = 0;
    u8 e;

    scr_clear();
    scr_puts(15, 2, "START GAME", COLOR_YELLOW);
    for (;;) {
        put_item(8, (u8)(cur == 0), "HUMAN VS AI", COLOR_WHITE);
        put_item(10, (u8)(cur == 1), "AI VS AI", COLOR_WHITE);
        put_item(12, (u8)(cur == 2), "BACK", COLOR_WHITE);
        if (kbhit()) {
            int c = cgetc();
            if (c == 'q' || c == 'Q') return 0;
            if (c == 0x11) e = JB_DOWN;
            else if (c == 0x91) e = JB_UP;
            else if (c == 13 || c == 10 || c == ' ') e = JB_FIRE;
            else continue;
        } else {
            e = joy_poll();
            if (!e) continue;
        }
        if (e & JB_FIRE) {
            sfx_move(0);
            return (u8)(cur == 2 ? 0 : cur + 1);
        }
        cur = (e & JB_UP) ? (u8)((cur + 2) % 3) : (u8)((cur + 1) % 3);
        sfx_menu();
    }
}

/* editor di posizione: scacchiera vuota, il cursore (ciano) si muove con
 * joystick/CRSR, FIRE scorre il pezzo sulla casa. Ritorna 0 = annullato,
 * 1 = human vs ai, 2 = ai vs ai (posizione gia' installata in board[]). */
static const u8 custCycle[13] = {
    0,
    MAKE_PIECE(PAWN, WHITE), MAKE_PIECE(KNIGHT, WHITE),
    MAKE_PIECE(BISHOP, WHITE), MAKE_PIECE(ROOK, WHITE),
    MAKE_PIECE(QUEEN, WHITE), MAKE_PIECE(KING, WHITE),
    MAKE_PIECE(PAWN, BLACK), MAKE_PIECE(KNIGHT, BLACK),
    MAKE_PIECE(BISHOP, BLACK), MAKE_PIECE(ROOK, BLACK),
    MAKE_PIECE(QUEEN, BLACK), MAKE_PIECE(KING, BLACK)
};

/* schermo dell'editor: scacchiera (con il cursore ciano) + pannello istruzioni */
static void custom_draw(u8 stm)
{
    draw_board();
    scr_puts(0, 2, "CUSTOM", COLOR_YELLOW);
    scr_puts(0, 4, "JOY/CRSR:MOVE", COLOR_WHITE);
    scr_puts(0, 5, "FIRE: PIECE", COLOR_WHITE);
    scr_puts(0, 6, "C: CLEAR", COLOR_WHITE);
    scr_puts(0, 7, stm ? "T: TURN BLACK" : "T: TURN WHITE", COLOR_WHITE);
    scr_puts(0, 8, "S: START", COLOR_WHITE);
    scr_puts(0, 9, "Q: BACK", COLOR_WHITE);
}

static u8 custom_menu(void)
{
    u8 cur = 0x14;                /* e2 */
    u8 stm = WHITE;
    u8 e;

    memset(board, 0, sizeof(board));
    h1 = h2 = joyFrom = 0xFF;
    flip = 0;
    emptyBoard = 0;
    joyCursor = cur;
    custom_draw(stm);

    for (;;) {
        if (kbhit()) {
            int c = cgetc();
            if (c == 'q' || c == 'Q') { joyCursor = 0xFF; return 0; }
            if (c == 'c' || c == 'C') e = 0x40;
            else if (c == 't' || c == 'T') e = 0x80;
            else if (c == 's' || c == 'S') e = 0x20;
            else if (c == 0x11) e = JB_DOWN;
            else if (c == 0x91) e = JB_UP;
            else if (c == 0x1d) e = JB_RIGHT;
            else if (c == 0x9d) e = JB_LEFT;
            else if (c == 13 || c == 10 || c == ' ') e = JB_FIRE;
            else continue;
        } else {
            e = joy_poll();
            if (!e) continue;
        }
        if (e == 0x40) {
            sfx_move(0);
            memset(board, 0, sizeof(board));
            custom_draw(stm);
            continue;
        }
        if (e == 0x80) {
            sfx_menu();
            stm ^= 1;
            scr_puts(0, 7, stm ? "T: TURN BLACK" : "T: TURN WHITE", COLOR_WHITE);
            continue;
        }
        if (e == 0x20) {
            u8 sm, err;
            sfx_move(0);
            sm = start_menu();
            custom_draw(stm);           /* start_menu pulisce lo schermo */
            if (!sm) continue;
            err = setup_custom_pos(stm);
            if (err) {
                sfx_error();
                scr_puts(0, 23, err == 1 ? "NEED 2 KINGS"
                                         : "KING IN CHECK", COLOR_LIGHTRED);
                continue;
            }
            joyCursor = 0xFF;
            return sm;
        }
        if (e & JB_FIRE) {
            u8 i, nxt;
            for (i = 0; i < 13 && custCycle[i] != board[cur]; i++) ;
            nxt = (u8)((i + 1) % 13);
            board[cur] = custCycle[nxt];
            sfx_menu();
            draw_square(cur);
            continue;
        }
        {
            u8 old = cur;
            if ((e & JB_UP)    && (cur >> 4) < 7) cur = (u8)(cur + 0x10);
            if ((e & JB_DOWN)  && (cur >> 4) > 0) cur = (u8)(cur - 0x10);
            if ((e & JB_LEFT)  && (cur & 7) > 0)  cur = (u8)(cur - 1);
            if ((e & JB_RIGHT) && (cur & 7) < 7)  cur = (u8)(cur + 1);
            if (cur != old) {
                joyCursor = cur;
                sfx_menu();
                draw_square(old);
                draw_square(cur);
            }
        }
    }
}

static void menu_run(void)
{
    u8 cur = level;
    u8 e;

    menu_clear();
    menu_headers();
    menu_draw(cur);
    for (;;) {
        if (kbhit()) {
            int c = cgetc();
            if (c == 0x11) e = JB_DOWN;          /* CRSR giu' */
            else if (c == 0x91) e = JB_UP;       /* CRSR su */
            else if (c == 13 || c == 10 || c == ' ') e = JB_FIRE;
            else continue;
        } else {
            e = joy_poll();
            if (!e) continue;
        }
        if (e & JB_FIRE) {
            if (cur < 4) level = cur;
            else if (cur == 4) human = humanSel = WHITE;
            else if (cur == 5) human = humanSel = BLACK;
            else if (cur == 6) {
                sfx_move(0);
                aiVsAi = 0;
                human = humanSel;    /* ripristina il colore dopo una partita AI vs AI */
                return;
            }
            else if (cur == 7) {
                sfx_move(0);
                if (!ai_menu()) {
                    menu_redraw(cur);
                    continue;
                }
                aiVsAi = 1;
                return;
            }
            else if (cur == 8) {
                u8 cm;
                sfx_move(0);
                cm = custom_menu();
                if (!cm) {
                    menu_redraw(cur);
                    continue;
                }
                customMode = 1;
                aiVsAi = (u8)(cm == 2);
                if (aiVsAi)
                    human = 0xFF;    /* nessun lato umano */
                else
                    human = humanSel;
                return;
            }
            else if (cur == 9) {
                sfx_move(0);
                credits_screen();
                menu_redraw(cur);
                continue;
            }
            else if (cur == 10) {
                sfx_move(0);
                help_screen();
                menu_redraw(cur);
                continue;
            }
            else {
                sfx_move(0);
                mcMode ^= 1;
                style_apply();
                menu_redraw(cur);
                continue;
            }
            sfx_move(0);
            menu_draw(cur);
            continue;
        }
        cur = (e & JB_UP) ? (u8)((cur + 11) % 12) : (u8)((cur + 1) % 12);
        sfx_menu();
        menu_draw(cur);
    }
}

static void game_over(const char *msg)
{
    u8 i;

    sfx_gameover();
    for (i = 0; i < PANEL_W; i++) {
        scr_put(i, OVER_ROW, 0x20, COLOR_BLACK);
        scr_put(i, OVER_KEY_ROW, 0x20, COLOR_BLACK);
    }
    scr_puts(0, OVER_ROW, msg, COLOR_YELLOW);
    scr_puts(0, OVER_KEY_ROW, "q:menu", COLOR_WHITE);
    for (;;) {
        int c = cgetc();
        if (c == 'q' || c == 'Q') return;
    }
}

/* annulla la mossa dell'umano e la risposta del computer ('u' nel gioco):
 * a livello di partita il motore mantiene un solo livello di undo, quindi
 * si riparte dalla posizione iniziale e si rigiocano le semimosse restanti */
/* annulla la mossa dell'umano e la risposta del computer ('u' nel gioco):
 * a livello di partita il motore mantiene un solo livello di undo, quindi
 * si riparte dalla posizione iniziale e si rigiocano le semimosse restanti;
 * il ridisegno e' incrementale: solo le case cambiate */
static void undo_pair(void)
{
    u8  oldB[128];
    u8  oh1 = h1, oh2 = h2, ojc = joyCursor, ojf = joyFrom;
    u16 i, m;
    u8  sq;
    char san[10];

    if (histLen < 2) {
        scr_puts(0, MSG_ROW, "no undo", COLOR_LIGHTRED);
        sfx_error();
        return;
    }
    memcpy(oldB, board, sizeof(oldB));
    histLen -= 2;
    new_game();
    histN = 0;
    histBase = 0;
    for (i = 0; i < histLen; i++) {
        m = gameHist[i];
        san_of(m, san);
        commit_move(m);
        win_push(m, san);
    }
    if (histLen) {
        h1 = M_FROM(gameHist[histLen - 1]);
        h2 = M_TO(gameHist[histLen - 1]);
        lastMover = PC(board[h2]);
    } else {
        h1 = h2 = 0xFF;
    }
    joyFrom = 0xFF;
    joyCursor = 0xFF;

    /* ridisegno incrementale: case con contenuto cambiato + evidenziazioni */
    for (sq = 0; sq < 128; sq++) {
        if (sq & 0x88) continue;
        if (oldB[sq] != board[sq]) draw_square(sq);
    }
    if (oh1 != h1) { draw_square(oh1); draw_square(h1); }
    if (oh2 != h2) { draw_square(oh2); draw_square(h2); }
    if (ojc != 0xFF) draw_square(ojc);
    if (ojf != 0xFF && ojf != ojc) draw_square(ojf);
    show_history();
}

/* 0 = torna al menu con 'q' */
static u8 game_loop(void)
{
    u16 m;
    s16 score;
    u32 t0, t1;

    for (;;) {
        if (aiVsAi)
            seg_open((u8)(side == WHITE ? SEG_PLAYER : SEG_AI));
        else
            seg_open((u8)(side == human ? SEG_PLAYER : SEG_AI));

        if (!has_legal_moves()) {
            if (in_check())
                game_over(side == WHITE ? "BLACK WINS" : "WHITE WINS");
            else
                game_over("STALEMATE");
            return 0;
        }
        if (fifty_moves()) { game_over("50 MOVE DRAW"); return 0; }
        if (repetition_count() >= 2) { game_over("DRAW: REPEAT"); return 0; }
        if (insufficient_material()) { game_over("MATERIAL"); return 0; }

        if (in_check()) {
            scr_puts(0, CHECK_ROW, "CHECK!", COLOR_YELLOW);
            sfx_check();
        } else
            scr_blank(0, CHECK_ROW, 8, COLOR_BLACK);

        show_status();

        if (side == human) {
            m = get_human_move();
            if (m == MENU_REQ) return 0;
            if (m == UNDO_REQ) { undo_pair(); continue; }
            apply_move(m);
        } else {
            /* libro d'aperture: mossa immediata, senza ricerca */
            m = book_probe();
            if (m != MOVE_NONE) {
                aiScore = 0;
                aiTicks = 0;
                apply_move(m);
                continue;
            }
            scr_puts(0, PROMPT_ROW, "thinking...", COLOR_WHITE);
            if (aiVsAi)
                set_level((u8)(side == WHITE ? ai1Level : ai2Level));
            t0 = (u32)clock();
            m = think(depth, nodeLimit, &score);
            t1 = (u32)clock();
            if (m == THINK_ABORT) return 0;   /* 'q' durante il pensiero */
            if (m == MOVE_NONE) continue;
            apply_move(m);
            aiScore = score;
            aiTicks = (u32)(t1 - t0);
        }
    }
}

/* callback della ricerca (chiamata da think() a ogni mossa di radice):
 * consuma il tasto 'q' per tornare al menu anche mentre l'AI pensa */
static u8 menu_check(void)
{
    if (!kbhit()) return 0;
    {
        int c = cgetc();
        if (c == 'q' || c == 'Q') return 1;
    }
    return 0;
}

int main(void)
{
    /* XSEG non viene azzerato dal crt0 (solo il BSS): lo stato UI che
       vi risiede va inizializzato esplicitamente, altrimenti al primo
       avvio residui casuali (es. customMode != 0) saltano new_game() */
    memset(&ui, 0, sizeof ui);
    h1 = 0xFF; h2 = 0xFF;
    joyCursor = 0xFF; joyFrom = 0xFF;

    POKE(0xD020, COLOR_BLACK);               /* bordo */
    POKE(0xD021, COLOR_BLACK);               /* corpi dei pezzi (bit 0) */

    POKE(0xDD00, (u8)((PEEK(0xDD00) & 0xFC) | 0x01));  /* banca VIC 2 */
    POKE(0xD018, 0xF2);                      /* schermo $BC00, charset $8800 */
    /* glyph casa vuota (0xE0): otto byte a 0xFF a $8F00, fuori dall'
       immagine CHARDAT che si ferma a glyph 207 ($8E7F) */
    memset((void *)0x8F00, 0xFF, 8);

    /* copia pristine dei glifi hires dei pezzi (glyph 64-171) in RAM
       fuori dal banco VIC: $0400-$075F e' la RAM dello "schermo" default
       del KERNAL, che non usiamo (lo schermo e' a $BC00). charset_img
       vive nel charset stesso ($8800), quindi non puo' fare da sorgente
       intatta: pieces_load() la riscrive convertendo. Da qui partono
       sia la conversione MC sia il ripristino hires. */
    memcpy((void *)0x0400, (void *)(CHR_BASE + 64 * 8), 108 * 8);

    init_engine();
    pollAbort = menu_check;

#ifdef TEST_AIVSAI
    /* build di verifica: salta title e menu, partita diretta AI vs AI
       con entrambe le AI al livello HARD (gioco automatico) */
    aiVsAi = 1;
    human = 0xFF;
    ai1Level = 2;
    ai2Level = 2;
    new_game();
    flip = 0;
    histN = 0; histBase = 0; histLen = 0;
    aiScore = 0; aiTicks = 0;
    timers_reset();
    draw_board();
    game_loop();
    return 0;
#endif

    title_screen();

    human = WHITE;

    for (;;) {
        /* menu: scacchiera pulita, senza le evidenziazioni giallo/rosa
           dell'ultima mossa della partita precedente */
        h1 = h2 = 0xFF;
        joyCursor = 0xFF;
        joyFrom = 0xFF;
        emptyBoard = 1;
        draw_board();
        emptyBoard = 0;

        menu_run();

        flip = (human == BLACK) ? 1 : 0;

        if (aiVsAi)
            human = 0xFF;            /* nessun lato umano */
        else
            set_level(level);

        if (!customMode)
            new_game();              /* custom: setup_custom_pos() ha gia' installato tutto */
        customMode = 0;
        histN = 0;
        histBase = 0;
        histLen = 0;
        aiScore = 0;
        aiTicks = 0;
        timers_reset();
        draw_board();

        if (game_loop())
            return 0;
    }
}
