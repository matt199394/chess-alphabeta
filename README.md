# CHESS 2026 (Commodore 64)

A small chess game for the Commodore 64, written in portable C89 with an
optional 6502 assembly move generator. The engine (search, evaluation, move
generation) is shared between targets; this repository contains only the C64
build.

## Features

- 3×3-character board (24×24) with custom-drawn pieces in a relocated charset.
- Human vs. computer and AI vs. AI. Strength is chosen as a selectable
  **level**: EASY (depth 2), MEDIUM (depth 8), HARD (depth 12), STRONG
  (depth 16), each with its own quiescence limit (0/2/4/6) and a safety
  think-time cap (0 = none, 8 s, 20 s, 90 s). On the C64 the depth is
  clamped to `MAXPLY - 2` (10 ply + 1 ply of quiescence: the per-ply move
  lists live in XSEG and beyond that quiescence would be left without a
  capture ply, i.e. a worse horizon than a shallower search); on
  emulator/host the top levels search 12/14 real ply. Per-player choice in
  the AI vs. AI menu.
- Cursor menu (joystick or CRSR keys, FIRE/RETURN/SPACE to confirm) to choose
  level and color, plus a full-screen **AI VS AI** submenu that picks the
  strength of each engine separately (AI 1 = white, AI 2 = black). The last
  item, **HIRES/MULTICOLOR**, switches the piece style at runtime: in
  multicolor mode the piece glyphs are converted on the fly from the
  solid hi-res ones and written back into the same charset slots, and
  the VIC-II MCM bit is set — both armies are solid (white pieces from
  `$D022`, black from `$D023`), the checkerboard becomes yellow/green,
  the cursor cyan, the player's departure square purple and the AI's
  last move red, since multicolor cells only accept colors 0–7. The
  white bodies carry no black outline (mixed bit pairs join the body).
- **CUSTOM** position editor: an empty board where the cursor (joystick or
  CRSR keys) places any piece on any square with FIRE (empty → white pieces →
  black pieces), `C` clears the board, `T` picks the side to move, `S` starts
  the game as human vs. AI or AI vs. AI. The position is validated: exactly
  one king per side, and the side not to move must not be in check. Castling
  is allowed only when king and rooks stand on their home squares.
- Per-player chess clocks (CIA1 jiffy clock via cc65 `clock()`, 50 Hz PAL /
  60 Hz NTSC), shown in the side panel and updated live while you think.
- **Material balance panel**: under the clocks, one row per side lists the
  letters of the pieces each side has captured (`P N B R Q`, labels `YOU`/`AI`
  or `AI1`/`AI2` in AI vs. AI games), plus a `bal` row with the point balance
  of the top side (P=1, N/B=3, R=5, Q=9).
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
  computer's (purple / red in multicolor mode); in AI vs. AI games
  yellow = AI 1 (white), pink/red = AI 2 (black).
  The highlight recolors the square field (one color per cell in hi-res
  char mode).
- The joystick cursor only appears once the stick is moved, and any
 keypress hides it: typing moves never leaves stray cursor squares on the
  board.
- **Opening book**: the first moves come instantly from a small book (131
  positions / 19 opening lines) generated offline with the same engine, so the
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

Requires the [cc65](https://cc65.github.io/) toolchain (`cl65`, developed and
tested with V2.19). Put its `bin/` directory on the `PATH` and point
`CC65_HOME` at the toolchain root:

```
make            # -> scacchi64.prg
make clean
PATH=/path/to/cc65/bin:$PATH CC65_HOME=/path/to/cc65 make
```

The build links with the custom config `c64-chess.cfg` (derived from the
default `c64.cfg`):

- `MAIN` (`$0801-$8800`, `fill = yes`): code, RODATA, DATA, INIT — the fill
  keeps the PRG a linear image loadable by the KERNAL;
- `CHARMEM` (`$8800-$8FFF`, `fill = yes`): holds the `CHARDAT` segment, the
  charset image (`src/charset_img.h`, 1664 bytes = glyphs 0-207) loaded
  directly from the PRG, so nothing is copied at runtime;
- `BSSRAM` (`$8E80-$8EFF`, `file = ""`): glyphs 208-255 of the charset block
  are unused, so those 128 bytes host the `BSS` segment (zeroed by the crt0
  via `zerobss` and the linker symbols `__BSS_RUN__`/`__BSS_SIZE__`);
- `BOOKRAM` (`$9000-$931F`): the opening book (`BOOK` segment, generated);
- `ONCRAM` (`$9320-$934B`): the `ONCE` segment (crt0 one-shot startup code);
  moving it out of `MAIN` frees precious room below `$8800`;
- `SRCHRAM` (`$934C-$A34B`, `fill = yes`): the `SRCHCODE` segment with the
  quiescence search and its helpers. The code below `$8800` had no room left
  for the new search pruning (LMP); keeping the PRG a linear image, this
  region lives in the file and pushes `XRAM2` up;
- `XRAM2` (`$9D4C-$BBFF`, `file = ""`): the `XSEG` segment with the search
  buffers (`moveBuf`/`scoreBuf`) and the other large engine arrays;
- `CSTAT` (`$C000-$CBFF`, `file = ""`): the `CSTAT` segment with the big
  engine tables (`zPiece` zobrist, `histTab` history heuristic) — XSEG no
  longer fits them. Free RAM under the C stack (top `$D000`), initialized
  by `init_engine()` like XSEG;

The PRG is one linear image from `$0801` to `$A34B`: charset at file offset
`$8001`, book at `$8801`, ONCE at `$8B21`, search code at `$8B4D`.

### The custom crt0

The C software stack does not sit under the program: the custom startup
`src/crt0-chess.s` (derived from cc65's `crt0.s`, one real change) places it at
`__CSTACK_TOP__` = `$D000` (weak symbol in `c64-chess.cfg`), so it grows down
inside the free RAM `$C000-$CFFF`, above the screen at `$BC00-$BFFF`. Why:
with the stock crt0 the stack top is `__MAIN_START__ + __MAIN_SIZE__` =
`$8800` (where the charset now lives) and the first `push` would write into
the screen/charset area — an earlier build had the stack at `$C000` and the
first push corrupted the last screen row at `$BFFF`. It is **not** linked in
the file: the stack RAM is outside the PRG and needs no loading.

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

`make testai` builds `chess-test.prg`, a verification build (`TEST_AIVSAI`)
that skips title and menu and starts an AI vs. AI game immediately with both
engines at HARD: useful to run automatic games in VICE
(`x64sc -warp -limitcycles ...`). The normal build is unchanged.

The build uses `-DUSE_ASM_MOVEGEN` (the `gen6502.s` move generator). The C
move generator remains available as a reference; the two paths must produce the
same legal moves.

## Memory organization

The game runs with the VIC-II in **bank 2** (`$8000-$BFFF`), selected by
`POKE($DD00, ... | $01)`. The layout is:

| Region | Address | Size | Notes |
|---|---|---|---|
| Program (code + RODATA + DATA + INIT) | `$0801` – `$8166` | ~31 KB | BASIC stub, code, const tables |
| BSS (static variables) | `$8E80` – `$8EAE` | 47 B | engine + UI scratch state, in the unused charset glyphs 208-255 (`BSSRAM` region); zeroed by the crt0 |
| Charset (custom) | `$8800` – `$8E7F` | 1664 B | `CHARDAT` segment, loaded from the PRG; the tail window `$8D80-$8E7F` (glyphs 176-207) stores the SAN history; the empty-square glyph `$E0` is written at `$8F00` by `main()` |
| Opening book | `$9000` – `$9290` | 657 B | `BOOK` segment, loaded from the PRG (`BOOKRAM` region); 131 entries of 5 B (24-bit Zobrist key + move) |
| ONCE (crt0 startup) | `$9320` – `$9345` | 38 B | `ONCRAM` region, executed once at boot |
| SRCHCODE (quiescence + helpers) | `$934C` – `$9CED` | ~2.5 KB | `SRCHCODE` segment, loaded from the PRG (`SRCHRAM` region) |
| XSEG (engine arrays + history) | `$9D4C` – `$BA96` | ~7.5 KB | `moveBuf`/`scoreBuf`, `undos`, zobrist tables (minus `zPiece`), `keyHist`, `board`, pin/killer tables; cleared/initialized in `init_engine()` |
| Screen (video matrix) | `$BC00` – `$BFFF` | 1000 B | 40×25, `$D018` = `$F2` |
| Color RAM | `$D800` – `$DBE7` | 1000 B | fixed hardware location |
| CSTAT (big engine tables) | `$C000` – `$CB3F` | ~2.9 KB | `zPiece` zobrist, `histTab` history; outside the PRG, initialized by `init_engine()` |
| Software stack | `$C000` – `$CFFF` | 4096 B | `__CSTACK_TOP__` = `$D000` (custom crt0), `__STACKSIZE__` = `$1000` (descends from `$D000`, well above `CSTAT`) |

**The critical constraint:** in VIC bank 2 the VIC sees RAM only in
`$8000-$8FFF`. `$9000-$9FFF` is the character ROM and `$A000-$BFFF` is the
BASIC ROM, so a charset placed at `$9000` is *ignored* (the VIC reads the ROM,
not your RAM). Therefore:

- the charset **must** live in `$8000-$8FFF` (it sits at `$8800`);
- program code, RODATA, DATA and INIT **must stay below `$8800`**, or
  they overwrite the charset (the linker config `c64-chess.cfg` enforces this
  by bounding `MAIN` at `$8800`); the BSS lives in the unused charset tail
  (`$8E80-$8EFF`, glyphs 208-255) and `ONCE` at `$91FA`, so neither competes
  for the room below `$8800`; the C stack is not part of this budget —
  `src/crt0-chess.s` puts it at `$C000-$CFFF` (top `$D000`);
- the screen sits at `$BC00`, the top of bank 2 — the VIC reads RAM there in
  bank 2, and `$A000-$BFFF` is RAM for the CPU once BASIC is switched off.

The engine arrays (search buffers, zobrist tables, `keyHist`, full game
history, `board`) break the charset rule for the *CPU only*: they live in
`XSEG` at `$9D4C-$BA96`, RAM the VIC never fetches (it only reads the screen
and the charset). The cc65 startup already switches the BASIC ROM off
(`$01 = ...110`), so the CPU always sees RAM there. **`XSEG` is not zeroed
by the startup code** (only the BSS is): `init_engine()` clears the engine
arrays and `main()` clears the UI state (`memset(&ui, ...)`) — a fresh boot
would otherwise start with random values there (this caused an empty board
plus a bogus "stalemate" on the very first game). After any change, check
`build/c64.map`: `MAIN` (last segment `INIT`) must end below `$8800`, `BSS`
below `$8F00` and `XSEG` below `$BC00` (the screen starts right there).

The charset image (`src/charset_img.h`, 1664 bytes = glyphs 0-207) contains
the "1-writer" text font (characters 0–63), the piece glyphs "Don's Gambit"
(extracted from `dongambit.png`, 24×24) **already decoded** (0 = piece pixel
drawn in the global background `$D021`, 1 = square pixel colored by color
RAM) and the menu cursor arrow: piece glyphs keep the
Don's Gambit layout — the **field of every cell is 1-bits** and gets the
square color from the color RAM (so the grey checkerboard stays visible
around the pieces), while the piece bodies are carved as 0-bits and take
the global `$D021` (black): black solid set starts at character 64
(`$40`), white outlined set at 118 (`$76`, the interior of the figure
shows the square color). In hi-res char mode one color-RAM color per cell
makes solid white bodies and a visible square color mutually exclusive.
Glyphs 208-255 are unused: their 128 bytes (`$8E80-$8EFF`) host the BSS
segment. The empty-square block (`$E0`, eight `$FF` bytes at `$8F00`) is
written by `main()` at boot instead of living in the image. The image is
placed at `$8800` by the linker (`CHARDAT` segment), so the loader writes it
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
- **LMP (late move pruning)** — at shallow depth (≤ 2) quiet moves beyond
  the first 6/12 are skipped entirely when alpha is nowhere near a mate:
  the quiescence search still evaluates the captures.

At the leaves it runs a **quiescence search** (captures/promotions only) so the
static evaluation is not taken while the position is still "noisy".

### Static evaluation

The evaluation is material plus **piece-square tables** (PST): one 64-byte
signed table per piece type, mirrored for black, so every positional term
below costs nothing at the leaves — no extra code runs, the tables are
indexed by square. To favour classical opening play the tables reward:

- **center control**: pawns on d4/e4/d5/e5 score the most, and the squares
  in front of the home pawns (c3–f3 / c6–f6) keep a small bonus so central
  pawn pushes are supported;
- **minor-piece development**: knights and bishops still on their home
  squares (b1/g1/b8/g8, c1/f1/c8/f8) carry a penalty, so developing pieces
  beats repeated pawn moves;
- **king safety (middlegame)**: castled squares score clearly above the
  uncastled home squares (g1 most, c1 next); the table is swapped for a
  separate endgame table when non-pawn material drops, where centralization
  of the king is worth more than shelter;
- the queen's home square keeps a small plus as a gentle anti-early-queen
  nudge.

All positional deltas are small compared to any piece value, so the engine
never gives material to chase a positional bonus.

- Pruning never changes the chosen move, only the node count.
- Best case visits about `2 * b^(d/2)` nodes instead of `b^d`.
- On the 6502, `alpha`/`beta` are 16-bit; mate scores are offset by the ply so
  a faster mate is preferred over a slower one.
