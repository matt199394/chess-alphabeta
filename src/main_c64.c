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
#include "font_writer.h"

static u8 flip;
static u8 level;
static u8 aiVsAi;                 /* 1 = partita AI (bianco) contro AI (nero) */
static u8 ai1Level = 2;           /* livello AI 1 (bianco) */
static u8 ai2Level = 2;           /* livello AI 2 (nero) */
static u8 humanSel = WHITE;       /* colore umano scelto nel menu (PLAY lo ripristina dopo una partita AI vs AI) */
static u8 h1, h2;                 /* ultima mossa (0xFF = nessuna) */
static u8 lastMover;              /* colore di chi ha fatto l'ultima mossa */
static u8 depth;
static u32 nodeLimit;
static u8 joyCursor;              /* casa 0x88 del cursore joystick */
static u8 joyFrom;                /* casa selezionata (0xFF = nessuna) */
static u8 human;                  /* colore dell'umano */
static s16 aiScore;
static u32 aiTicks;

/* cronologia per l'elenco e l'undo: ultime HIST_MAX semimosse, coppie
 * allineate (lo scarto avviene a due a due) */
#define HIST_MAX 22
#define HIST_LEN 384               /* semimosse conservate per l'undo */
static u16 histBase;              /* semimosse scartate dall'inizio partita */
static u8  histN;
static u16 histLen;               /* semimosse totali della partita */

/* storia completa della partita, in XSEG (RAM a $9000-$BFFF, vedi
 * c64-chess.cfg): la finestra del display tiene solo le ultime HIST_MAX
 * semimosse, ma l'undo deve poter rigiocare da posizione iniziale anche
 * a partita lunga */
#pragma bss-name(push, "XSEG")
static u16 gameHist[HIST_LEN];
#pragma bss-name(pop)

/* richieste speciali di get_human_move (non sono mosse legali: > 13 bit) */
#define UNDO_REQ ((u16)0xFFFE)
#define MENU_REQ ((u16)0xFFFD)
static u8  emptyBoard;           /* 1 = disegna la scacchiera senza pezzi (menu) */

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
#define NODI_ROW   4
#define VAL_ROW    5
#define DEPTH_ROW  6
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

/* ================================================================== */
/* glyph dei pezzi "Don's Gambit" (estratti da dongambit.png, 24x24):  */
/* charset HIRES, 3x3 caratteri per casa = 9 glyph per pezzo.          */
/* bit 0 = pezzo ($D021 nero), bit 1 = casa (color RAM). I neri sono   */
/* riempimenti solidi esatti, i bianchi il contorno del pezzo (in hires*/
/* il bianco pieno su casa colorata non e' rappresentabile).           */
/* ordine: [colore][tipo][cella cr*3+cc][8 byte], byte gia' decodificati */
/* ================================================================== */

static const u8 glyph_hi[2][6][9][8] = {
    /* neri (solidi) */ {
        /* pawn */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xC3, 0x81, 0x00, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0x00, 0x81, 0x00, 0x81, 0xC3, 0xC3, 0x81, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFE, 0xFC, 0xFC, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0x3F, 0x3F, 0xFF, 0x1F, 0x1F, 0xFF, 0xFF },
        },
        /* knight */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE, 0xFC, 0xF8 },
            { 0xFF, 0xFF, 0xD7, 0x83, 0x00, 0x20, 0x00, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x3F, 0x1F },
            { 0xF0, 0xE0, 0xE0, 0xF1, 0xFF, 0xFF, 0xFE, 0xFC },
            { 0x00, 0x00, 0x00, 0x80, 0x80, 0x00, 0x00, 0x00 },
            { 0x8F, 0x4F, 0x27, 0x27, 0x17, 0x13, 0x0B, 0x0B },
            { 0xFC, 0xFE, 0xFE, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x03, 0x07, 0x07, 0xFF, 0x07, 0x07, 0xFF, 0xFF },
        },
        /* bishop */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xE7, 0xC3, 0xE7, 0xC3, 0x81, 0x08 },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFE, 0xFE, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0x10, 0x20, 0x00, 0x00, 0x00, 0x81, 0x00, 0x81 },
            { 0xFF, 0x7F, 0x7F, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFE, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0x81, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x7F, 0xFF, 0x1F, 0x1F, 0xFF, 0xFF },
        },
        /* rook */
        {
            { 0xFF, 0xFF, 0xFF, 0xF8, 0xF8, 0xF8, 0xF8, 0xFC },
            { 0xFF, 0xFF, 0xFF, 0xC3, 0xC3, 0x00, 0x00, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0x1F, 0x1F, 0x1F, 0x1F, 0x3F },
            { 0xFF, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE },
            { 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
            { 0xFF, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F },
            { 0xFF, 0xFC, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0xFF, 0x3F, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
        /* queen */
        {
            { 0xFF, 0xE7, 0xE7, 0xF6, 0xF2, 0xF2, 0xF8, 0xF8 },
            { 0xFF, 0xE7, 0xE7, 0x66, 0x66, 0x24, 0x24, 0x00 },
            { 0xFF, 0xE7, 0xE7, 0x6F, 0x4F, 0x4F, 0x1F, 0x1F },
            { 0xF8, 0xFC, 0xFF, 0xFE, 0xFF, 0xFF, 0xFF, 0xFE },
            { 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00 },
            { 0x1F, 0x3F, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0x7F },
            { 0xFE, 0xFC, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0x3F, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
        /* king */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xF0, 0xE0, 0xE0, 0xE0 },
            { 0xE7, 0x81, 0xE7, 0xE7, 0xE7, 0x42, 0x00, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 0x07, 0x07, 0x07 },
            { 0xE0, 0xF0, 0xF8, 0xFF, 0xFE, 0xFF, 0xFF, 0xFF },
            { 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00 },
            { 0x07, 0x0F, 0x1F, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF },
            { 0xFE, 0xFC, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0x3F, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
    },
    /* bianchi (contorno) */ {
        /* pawn */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xC3, 0xBD, 0x7E, 0x7E },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0x7E, 0xBD, 0x7E, 0xBD, 0xDB, 0xDB, 0xBD, 0x7E },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFE, 0xFD, 0xFC, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0xBF, 0x3F, 0xFF, 0x1F, 0x1F, 0xFF, 0xFF },
        },
        /* knight */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE, 0xFD, 0xFB },
            { 0xFF, 0xFF, 0xD7, 0xAB, 0x5C, 0xAF, 0xDF, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xBF, 0x5F },
            { 0xF7, 0xEF, 0xEE, 0xF1, 0xFF, 0xFF, 0xFE, 0xFD },
            { 0xFE, 0xFF, 0x7F, 0xBF, 0xBF, 0x7F, 0xFF, 0xFF },
            { 0xAF, 0x4F, 0xA7, 0xA7, 0xD7, 0xD3, 0xEB, 0xEB },
            { 0xFD, 0xFE, 0xFE, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0xF3, 0xF7, 0x07, 0xFF, 0x07, 0x07, 0xFF, 0xFF },
        },
        /* bishop */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xE7, 0xDB, 0xE7, 0xDB, 0xB5, 0x6A },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFE, 0xFE, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0x56, 0xAF, 0xDF, 0xFF, 0x7E, 0xBD, 0x7E, 0xBD },
            { 0xFF, 0x7F, 0x7F, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0xFE, 0xFF, 0xF8, 0xF8, 0xFF, 0xFF },
            { 0xBD, 0x7E, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x7F, 0xFF, 0x1F, 0x1F, 0xFF, 0xFF },
        },
        /* rook */
        {
            { 0xFF, 0xFF, 0xFF, 0xF8, 0xFA, 0xFB, 0xFB, 0xFC },
            { 0xFF, 0xFF, 0xFF, 0xC3, 0xDB, 0x3C, 0xFF, 0x00 },
            { 0xFF, 0xFF, 0xFF, 0x1F, 0x5F, 0xDF, 0xDF, 0x3F },
            { 0xFF, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xFE },
            { 0xFF, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 },
            { 0xFF, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F },
            { 0xFF, 0xFC, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0xFF, 0x3F, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
        /* queen */
        {
            { 0xFF, 0xE7, 0xE7, 0xF6, 0xF2, 0xF2, 0xF9, 0xFB },
            { 0xFF, 0xE7, 0xE7, 0x66, 0x66, 0xA5, 0xA5, 0xDB },
            { 0xFF, 0xE7, 0xE7, 0x6F, 0x4F, 0x4F, 0x9F, 0xDF },
            { 0xFB, 0xFC, 0xFF, 0xFE, 0xFF, 0xFF, 0xFF, 0xFE },
            { 0xFF, 0x00, 0xFF, 0x00, 0x7E, 0x7E, 0x7E, 0xFF },
            { 0xDF, 0x3F, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0x7F },
            { 0xFE, 0xFD, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0xBF, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
        /* king */
        {
            { 0xFF, 0xFF, 0xFF, 0xFF, 0xF0, 0xEF, 0xEF, 0xEF },
            { 0xE7, 0x99, 0xE7, 0xE7, 0xE7, 0x5A, 0xBD, 0xFF },
            { 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 0xF7, 0xF7, 0xF7 },
            { 0xEF, 0xF7, 0xF8, 0xFF, 0xFE, 0xFF, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x7E, 0x7E, 0x7E },
            { 0xF7, 0xEF, 0x1F, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF },
            { 0xFE, 0xFD, 0xF8, 0xFF, 0xF0, 0xF0, 0xFF, 0xFF },
            { 0xFF, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
            { 0x7F, 0xBF, 0x1F, 0xFF, 0x0F, 0x0F, 0xFF, 0xFF },
        },
    },
};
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
    POKE((u16)(COL_BASE + o), color);
}

static void scr_puts(u8 x, u8 y, const char *s, u8 color)
{
    while (*s) {
        scr_put(x, y, to_screen(*s), color);
        x++;
        s++;
    }
}

static void scr_unum(u8 x, u8 y, unsigned int v, u8 color)
{
    char b[8];
    utoa(v, b, 10);
    scr_puts(x, y, b, color);
}

static void scr_snum(u8 x, u8 y, s16 v, u8 color)
{
    char b[8];
    itoa(v, b, 10);
    scr_puts(x, y, b, color);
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
static const unsigned char cursorArrow[8] = {
    0x40, 0x60, 0x70, 0x78, 0x78, 0x70, 0x60, 0x40
};

/* '=' leggibile al posto del '+' grande del font (glyph 0x1F) */
static const unsigned char equalsGlyph[8] = {
    0x00, 0x00, 0x3C, 0x3C, 0x00, 0x3C, 0x3C, 0x00
};

/* ------------------------------------------------------------------ */
/* charset custom                                                     */
/* ------------------------------------------------------------------ */

static void install_charset(void)
{
    u8 t, cell, i, c;
    u16 j;

    /* azzera tutto il charset tranne la finestra 1408-1663 ($8D80-$8E7F,
       glyph 176-207: mai disegnati) riservata alla cronologia mosse */
    for (j = 0; j < 2048; j++) {
        if (j < 1408 || j >= 1664)
            POKE((u16)(CHR_BASE + j), 0x00);
    }

    /* font "1-writer": solo i glyph 0x00-0x3F (testo: A-Z, cifre, punteggiatura) */
    for (j = 0; j < 512; j++) {
        POKE((u16)(CHR_BASE + j), font_writer[j]);
    }

    /* cursore dei menu: freccia al posto del glyph '<' (mai usato) */
    for (i = 0; i < 8; i++) {
        POKE((u16)(CHR_BASE + CURSOR_CHR * 8 + i), cursorArrow[i]);
    }

    /* '=' leggibile al posto del '+' grande del font (glyph 0x1F) */
    for (i = 0; i < 8; i++) {
        POKE((u16)(CHR_BASE + 0x1F * 8 + i), equalsGlyph[i]);
    }

    /* blocco solido al glyph 0xE0: case vuote (tutti i bit a 1 =
       colore casa dal color RAM) */
    for (j = 0; j < 8; j++) {
        POKE((u16)(CHR_BASE + 0xE0 * 8 + j), 0xFF);
    }

    /* pezzi "Don's Gambit": glyph hires da 0x40 (neri solidi) e 0x76
       (bianchi contorno), 9 caratteri per pezzo, byte gia' decodificati */
    for (c = 0; c < 2; c++) {
        for (t = 0; t < 6; t++) {
            for (cell = 0; cell < 9; cell++) {
                u16 a = (u16)(CHR_BASE + (64 + c * 54 + t * 9 + cell) * 8);
                for (i = 0; i < 8; i++) {
                    POKE((u16)(a + i), glyph_hi[c][t][cell][i]);
                }
            }
        }
    }
}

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

static u32 plSec, aiSec;
static u32 segT0;                    /* clock() all'apertura del segmento */
static u32 lastShown;                /* ultimo secondo mostrato (refresh live) */
static u8  segWho;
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
   glyph hires: neri da 0x40, bianchi da 0x76, 9 char per pezzo */
static u8 piece_code(u8 p, u8 cr, u8 cc)
{
    u8 t, base;

    if (!p) return 0xE0;                     /* casa vuota: tutto blocco */

    t = (u8)(PT(p) - 1);
    base = (PC(p) == BLACK) ? 64 : 118;

    return (u8)(base + t * 9 + cr * 3 + cc);
}

/* colore della casa: chiaro/scuro a scacchiera; giallo = selezione o
   destinazione dell'ultima mossa, cyan = cursore joystick */
static u8 square_color(u8 sq)
{
    u8 rank = (u8)(sq >> 4);
    u8 file = (u8)(sq & 7);

    /* ultima mossa: giallo se l'ha fatta l'umano (o l'AI1 in AI vs AI),
       rosa se l'ha fatta l'AI (o l'AI2) */
    if (sq == h2) {
        if (aiVsAi) return (lastMover == WHITE) ? COLOR_YELLOW : COLOR_LIGHTRED;
        return (lastMover == human) ? COLOR_YELLOW : COLOR_LIGHTRED;
    }
    if (sq == joyFrom) return COLOR_YELLOW;
    if (sq == joyCursor) return COLOR_CYAN;
    /* a1 scura: (traversa+colonna) pari -> scura, dispari -> chiara */
    return ((rank + file) & 1) ? COLOR_GRAY3 : COLOR_BLUE;
}

/* disegna una casa 3x3: sfondo colorato (reverse) e pezzo "scavato" */
static void draw_square(u8 sq)
{
    u8 r, f, x, y, cr, cc, p, col, code;
    u16 sbase;

    p = board[sq];
    if (emptyBoard) p = 0;
    col = square_color(sq);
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
 * solo le ultime HIST_LEN (partite oltre 192 mosse: caso teorico) */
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

/* parametri di ricerca per livello (0 easy .. 3 strong) */
static void set_level(u8 l)
{
    switch (l) {
        case 0:  depth = 1; nodeLimit = 0; quiesceMax = 0; thinkSeconds = 0; break;
        case 1:  depth = 4; nodeLimit = 0; quiesceMax = 2; thinkSeconds = 8; break;
        case 2:  depth = 6; nodeLimit = 0; quiesceMax = 4; thinkSeconds = 20; break;
        default: depth = 8; nodeLimit = 0; quiesceMax = 6; thinkSeconds = 90; break;
    }
}

static void show_status(void)
{
    scr_puts(0, TIME_YOU_ROW, aiVsAi ? "AI1" : "YOU", COLOR_WHITE);
    scr_time(4, TIME_YOU_ROW, player_secs(), COLOR_WHITE);
    scr_puts(0, TIME_AI_ROW, aiVsAi ? "AI2" : "AI", COLOR_WHITE);
    scr_time(4, TIME_AI_ROW, ai_secs(), COLOR_WHITE);
    lastShown = player_secs();

    scr_puts(0, NODI_ROW, "nodes", COLOR_WHITE);
    scr_unum(6, NODI_ROW, (unsigned int)(nodes / 1000UL), COLOR_WHITE);
    scr_puts(9, NODI_ROW, "k", COLOR_WHITE);

    scr_puts(0, VAL_ROW, "val", COLOR_WHITE);
    scr_snum(4, VAL_ROW, aiScore, COLOR_WHITE);

    scr_puts(0, DEPTH_ROW, "d", COLOR_WHITE);
    scr_unum(1, DEPTH_ROW, (unsigned int)thinkDepth, COLOR_WHITE);
    scr_puts(3, DEPTH_ROW, "t", COLOR_WHITE);
    scr_unum(4, DEPTH_ROW, (unsigned int)(aiTicks / 60UL), COLOR_WHITE);
    scr_puts(7, DEPTH_ROW, "s", COLOR_WHITE);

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

    /* bianchi in alto: back rank (righe 6-8) e pedoni (9-11) */
    for (r = 0; r < 2; r++) {
        for (f = 0; f < 8; f++) {
            u8 p = (r == 0) ? MAKE_PIECE((u8)(backrank[f] + 1), WHITE)
                            : MAKE_PIECE(PAWN, WHITE);
            title_square((u8)(x + 3 * f), (u8)(6 + 3 * r), p,
                         ((f + r) & 1) ? COLOR_GRAY3 : COLOR_BLUE);
        }
    }

    /* neri in basso, pedoni verso il centro (15-17) e back rank (18-20) */
    for (r = 0; r < 2; r++) {
        for (f = 0; f < 8; f++) {
            u8 p = (r == 0) ? MAKE_PIECE(PAWN, BLACK)
                            : MAKE_PIECE((u8)(backrank[f] + 1), BLACK);
            title_square((u8)(x + 3 * f), (u8)(15 + 3 * r), p,
                         ((f + r) & 1) ? COLOR_GRAY3 : COLOR_BLUE);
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

    scr_puts(2, 10, "ENGINE", COLOR_WHITE);
    scr_puts(2, 11, "ALPHA-BETA + PVS", COLOR_LIGHTGREEN);
    scr_puts(2, 12, "NULL MOVE, CHECK EXT", COLOR_LIGHTGREEN);
    scr_puts(2, 13, "KILLER + HISTORY", COLOR_LIGHTGREEN);
    scr_puts(2, 14, "QUIESCENCE, DEPTH 1-8", COLOR_LIGHTGREEN);
    scr_puts(2, 15, "EASY MEDIUM HARD STRONG", COLOR_LIGHTGREEN);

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

    joyCursor = kingSq[side];
    joyFrom = 0xFF;
    paint_sq(joyCursor);

    for (;;) {
        if (kbhit()) {
            int c = cgetc();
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
 * freccia; su/giu' ricircolano sui 10 elementi (4 livelli, 2 colori,
 * PLAY, AI VS AI, CREDITS, HELP) */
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
    put_item(17, (u8)(cur == 8), "CREDITS", COLOR_WHITE);
    put_item(18, (u8)(cur == 9), "HELP", COLOR_WHITE);
}

/* intestazioni del pannello menu (menu_run e ritorno dai credits) */
static void menu_headers(void)
{
    scr_puts(0, 2, "LEVEL", COLOR_WHITE);
    scr_puts(0, 9, "COLOR", COLOR_WHITE);
    scr_puts(0, 20, "JOY/CRSR FIRE", COLOR_WHITE);
    scr_puts(0, 21, "Q:MENU", COLOR_WHITE);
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
        put_item((u8)(12 + i), (u8)(i + 4 == cur), lvName[i],
                 (u8)(ai2Level == i ? COLOR_YELLOW : COLOR_WHITE));
    }
    put_item(17, (u8)(cur == 8), "START", COLOR_WHITE);
}

static u8 ai_menu(void)
{
    u8 cur = 0;
    u8 e;

    scr_clear();
    scr_puts(16, 2, "AI VS AI", COLOR_YELLOW);
    scr_puts(2, 5, "AI 1 (WHITE)", COLOR_WHITE);
    scr_puts(2, 11, "AI 2 (BLACK)", COLOR_WHITE);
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
                sfx_move(0);
                credits_screen();
                menu_redraw(cur);
                continue;
            }
            else {
                sfx_move(0);
                help_screen();
                menu_redraw(cur);
                continue;
            }
            sfx_move(0);
            menu_draw(cur);
            continue;
        }
        cur = (e & JB_UP) ? (u8)((cur + 9) % 10) : (u8)((cur + 1) % 10);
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
        if (repetition_count() >= 2) { game_over("REPETITION"); return 0; }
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
    POKE(0xD020, COLOR_BLACK);               /* bordo */
    POKE(0xD021, COLOR_BLACK);               /* sfondo */

    install_charset();
    POKE(0xDD00, (u8)((PEEK(0xDD00) & 0xFC) | 0x01));  /* banca VIC 2 */
    POKE(0xD018, 0xF2);                      /* schermo $BC00, charset $8800 */

    init_engine();
    pollAbort = menu_check;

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

        new_game();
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
