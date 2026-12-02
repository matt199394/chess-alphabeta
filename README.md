# CHESS 2026 (Commodore 64)

A small chess game for the Commodore 64, written in portable C89 with an
optional 6502 assembly move generator. The engine (search, evaluation, move
generation) is shared between targets; this repository contains only the C64
build.

## Features

- 3×3-character board (24×24) with custom-drawn pieces in a relocated charset.
- Human vs. computer and AI vs. AI, 4 difficulty levels per player (time-limited).
- Cursor menu (joystick or CRSR keys, FIRE/RETURN/SPACE to confirm) to choose
  level and color, plus a full-screen **AI VS AI** submenu that picks the
  strength of each engine separately (AI 1 = white, AI 2 = black).
- **CUSTOM** position editor: an empty board where the cursor (joystick or
  CRSR keys) places any piece on any square with FIRE (empty → white pieces →
  black pieces), `C` clears the board, `T` picks the side to move, `S` starts
  the game as human vs. AI or AI vs. AI. The position is validated: exactly
  one king per side, and the side not to move must not be in check. Castling
  is allowed only when king and rooks stand on their home squares.
- Per-player chess clocks (CIA1 jiffy clock via cc65 `clock()`, 50 Hz PAL /
  60 Hz NTSC), shown in the side panel and updated live while you think.
- Material balance line in the side panel (`mat`), in pawn units
  (P=1 N=3 B=3 R=5 Q=9): it shows who is ahead and by how much, e.g.
  `mat AI+1` (a captured pawn) or `mat AI1+6` (two captured bishops);
  yellow = white ahead, pink = black ahead, `mat =` when level.
- Move list in international algebraic notation (SAN), with disambiguation,
  `O-O`/`O-O-O`, `=Q`, `+`/`#`.
- Undo of the last move pair with `u` (only the changed squares are
  redrawn); back to the menu with `q` at any time, even while the computer
  is thinking.
- Low-contrast grey checkerboard (light/dark grey squares, as requested by
  CSDB feedback). Don's Gambit rendering: every glyph's **field is 1-bits**
  colored with the square color, so the checkerboard stays visible around
  the pieces; piece bodies are carved as 0-bits and take the global
  `$D021` (black) — black pieces are solid, white pieces are outlined
  (the square shows through). In hi-res char mode one color-RAM color per
  8×8 cell makes solid white bodies and a visible square color mutually
  exclusive; `tools/white_solid.py` can regenerate a solid-white set
  (inverted black glyphs) if preferred.
- Last-move highlight: yellow for the player's move, pink for the
  computer's; in AI vs. AI games yellow = AI 1 (white), pink = AI 2 (black).
  The highlight recolors the square field (one color per cell in hi-res
  char mode).
- The joystick cursor only appears once the stick is moved, and any
 keypress hides it: typing moves never leaves stray cursor squares on the
  board.
- **Opening book**: the first moves come instantly from a small book (126
  positions / 14 opening lines) generated offline with the same engine, so the
  Zobrist keys are identical by construction. Every book move is validated
  against the legal move list before being played; out of the book the engine
  falls back to the normal search.
- Input by keyboard (`e2e4`) or joystick (port 2, fallback port 1).
- SID sound effects (as in esp32chess `chessui`): "tock" per move (heavier
  thud on captures), double beep on check, descending jingle at game over,
  low double thud on errors.
- English UI, title `CHESS 2026`.
- Incremental board redraw (only the affected squares after a move).

## Build

Requires the [cc65](https://cc65.github.io/) toolchain (`cl65`).

```
make            # -> scacchi64.prg
make clean
```

The build links with the custom config `c64-chess.cfg` (derived from the
default `c64.cfg`): it adds a `BOOKRAM` region at `$9000-$923F` holding the
opening book (`BOOK` segment, generated), an `XRAM2` region at `$9240-$BBFF`
holding the `XSEG` segment with the search buffers (`moveBuf`/`scoreBuf`) and
the history table (`histTab`), and a `CHARMEM` region at `$8800-$8FFF` holding
the `CHARDAT` segment: the complete charset image (`src/charset_img.h`) is
loaded directly from the PRG file, so nothing is copied at runtime. `MAIN`
uses `fill = yes` to keep the PRG a linear image up to `$8800`.

The C software stack does not sit under the program: the custom startup
`src/crt0-chess.s` (a one-line change from cc65's `crt0.s`) places it at
`__CSTACK_TOP__` = `$D000`, so it grows down inside the free RAM
`$C000-$CFFF`, above the screen at `$BC00-$BFFF`, and the program may use
the whole space up to `$8800`.

To regenerate the opening book after editing `tools/book_lines.txt` (coordinate
notation, castling as the king move, one line per variation), run on a PC:

```
gcc -O2 -Isrc tools/mkbook.c src/chess.c -o /tmp/mkbook
/tmp/mkbook < tools/book_lines.txt > src/book.c
```

The Zobrist keys use the deterministic LCG of `init_engine()`, so the table
generated on the PC matches the C64 byte for byte.

Run in VICE:

```
c1541 -format "chess,01" d64 chess.d64 -write scacchi64.prg chess
x64sc -autostart chess.d64
```

The build uses `-DUSE_ASM_MOVEGEN` (the `gen6502.s` move generator). The C
move generator remains available as a reference; the two paths must produce the
same legal moves.

## Memory organization

The game runs with the VIC-II in **bank 2** (`$8000-$BFFF`), selected by
`POKE($DD00, ... | $01)`. The layout is:

| Region | Address | Size | Notes |
|---|---|---|---|
| Program (code + RODATA + DATA) | `$0801` – `$876A` | ~32 KB | BASIC stub, code, const tables |
| BSS (static variables) | `$876B` – `$87DC` | ~114 B | engine state (UI state lives in XSEG; reuses the ONCE segment) |
| Opening book | `$9000` – `$91F9` | 504 B | `BOOK` segment, loaded from the PRG (`BOOKRAM` region) |
| XSEG (engine arrays + history) | `$9240` – `$BBD4` | ~10.7 KB | `moveBuf`/`scoreBuf`, `undos`, zobrist tables, `keyHist`, `gameHist`, `histTab`, `board`, pin/killer tables; cleared/initialized in `init_engine()` |
| Charset (custom) | `$8800` – `$8FFF` | 2048 B | loaded from the PRG (`CHARDAT` segment); the tail window `$8D80-$8E7F` stores the SAN history |
| Screen (video matrix) | `$BC00` – `$BFFF` | 1000 B | 40×25, `$D018` = `$F2` |
| Color RAM | `$D800` – `$DBE7` | 1000 B | fixed hardware location |
| Software stack | `$C000` – `$CFFF` | 4096 B | `__HIMEM__` = `$D000`, `__STACKSIZE__` = `$1000` |

**The critical constraint:** in VIC bank 2 the VIC sees RAM only in
`$8000-$8FFF`. `$9000-$9FFF` is the character ROM and `$A000-$BFFF` is the
BASIC ROM, so a charset placed at `$9000` is *ignored* (the VIC reads the ROM,
not your RAM). Therefore:

- the charset **must** live in `$8000-$8FFF` (it sits at `$8800`);
- program code, RODATA, DATA, ONCE and BSS **must stay below `$8800`**, or
  they overwrite the charset (the linker config `c64-chess.cfg` enforces this
  by bounding the `MAIN` and `BSS` regions at `$8800`); the C stack is not
  part of this budget — `src/crt0-chess.s` puts it at `$C000-$CFFF`
  (top `$D000`);
- the screen sits at `$BC00`, the top of bank 2 — the VIC reads RAM there in
  bank 2, and `$A000-$BFFF` is RAM for the CPU once BASIC is switched off.

The engine arrays (search buffers, zobrist tables, `keyHist`, full game
history, `board`) break the charset rule for the *CPU only*: they live in
`XSEG` at `$9240-$BBD5`, RAM the VIC never fetches (it only reads the screen
and the charset). The cc65 startup already switches the BASIC ROM off
(`$01 = ...110`), so the CPU always sees RAM there. **`XSEG` is not zeroed
by the startup code** (only the BSS is): `init_engine()` clears the engine
arrays and `main()` clears the UI state (`memset(&ui, ...)`) — a fresh boot
would otherwise start with random values there (this caused an empty board
plus a bogus "stalemate" on the very first game). The BSS is placed right
after the code, so **every added function/variable pushes the BSS up**. After
any change, check `build/c64.map`: the `BSS` segment must end below `$8800`
and `XSEG` below `$BBFF` (the screen at `$BC00` starts right after).

The charset image (`src/charset_img.h`, 2048 bytes) contains the "1-writer"
text font (characters 0–63), the piece glyphs "Don's Gambit" (extracted from
`dongambit.png`, 24×24) **already decoded** (0 = piece pixel drawn in the
global background `$D021`, 1 = square pixel colored by color RAM), the menu
cursor arrow and the empty-square block at `$E0`: piece glyphs keep the
Don's Gambit layout — the **field of every cell is 1-bits** and gets the
square color from the color RAM (so the grey checkerboard stays visible
around the pieces), while the piece bodies are carved as 0-bits and take
the global `$D021` (black): black solid set starts at character 64
(`$40`), white outlined set at 118 (`$76`, the interior of the figure
shows the square color). In hi-res char mode one color-RAM color per cell
makes solid white bodies and a visible square color mutually exclusive.
The image is placed
at `$8800` by the linker (`CHARDAT` segment), so the loader writes it
straight into VIC bank 2; `src/font_writer.h` and the glyph tables remain in
the repository as the source data the image was generated from.

## Alpha-beta pruning

The engine chooses a move with a **negamax alpha-beta** search. It alternates
between maximizing (side to move) and minimizing (opponent), carrying two
bounds down the tree:

- **alpha** — best score the maximizing side is already guaranteed;
- **beta** — best score the minimizing side is already guaranteed.

A *beta cutoff* (`score >= beta`) prunes the remaining moves at a node, because
the opponent would never allow this position. The search returns exactly the
same move as plain minimax, but visits far fewer nodes.

```
function search(depth, alpha, beta):
    if depth == 0:
        return evaluate()

    best = -infinity
    for each move:
        make(move)
        score = -search(depth - 1, -beta, -alpha)
        unmake(move)

        if score > best:
            best = score
        if best > alpha:
            alpha = best
        if alpha >= beta:
            break              # beta cutoff

    return alpha
```

Alpha-beta is most effective when good moves are tried first. The engine orders
moves with:

- **MVV-LVA** — most valuable victim, least valuable attacker, for captures;
- **killer moves** — quiet moves that caused a cutoff at the same depth;
- **history heuristic** — quiet moves ranked by the cutoffs they caused, used
  at depth >= 3 nodes;
- **iterative deepening** — the best move of the previous depth is tried first.

The search also uses:

- **PVS** (principal variation search), at internal nodes and at the root —
  after the first move every move is searched with a null window and only
  re-searched if it beats alpha;
- **null-move pruning** (R=2) — pass the turn and search shallower; if the
  score still fails high, the position is strong enough to cut. Guarded by
  `npm > 1300` (no zugzwang in middlegames) and disabled in check;
- **check extension** — a node in check searches one ply deeper;
- **LMR (late move reductions)** — quiet moves tried after the first few, out
  of check, are searched one ply shallower; if the reduction is refuted
  (`score > alpha`) the PVS re-search below runs at full depth anyway.

At the leaves it runs a **quiescence search** (captures/promotions only) so the
static evaluation is not taken while the position is still "noisy".

- Pruning never changes the chosen move, only the node count.
- Best case visits about `2 * b^(d/2)` nodes instead of `b^d`.
- On the 6502, `alpha`/`beta` are 16-bit; mate scores are offset by the ply so
  a faster mate is preferred over a slower one.
