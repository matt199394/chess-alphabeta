# Match: Colossus Chess 2026 vs Chess 2026 (motore del PRG C64)

Test svolto in sandbox Linux (5 core, 6 GB RAM). Due campagne:

1. `game1`/`game2` — velocità PC piena, 5 s/mossa, 2 partite.
2. Campagna A/B a tempi 5/10/30/60 s con **emulazione della velocità del C64**
   (cap nodi): baseline (HEAD 720e07d) contro versione con potature di ricerca
   (reverse futility, futility a depth 1, history da depth 2).

## Emulazione della velocità del C64 (assunzione documentata)

Su PC il motore completa la profondità 8 in 1–3 s, quindi tempi fissi da
5/10/30/60 s darebbero tutti la stessa mossa. L'harness `c64harness.c` accetta
`C64_NPS` e `CHESS2026_MOVETIME` e limita la ricerca a `C64_NPS × movetime`
nodi (il `think()` del motore ha già un limite di nodi, con aborto pulito che
conserva la migliore iterazione completata).

**C64_NPS = 1000 nodi/s**: la partenza a depth 5 costa 6285 nodi, coerente con
l'impostazione "5 SEC" del menu C64 (~1000–1300 nodi/s reali del C64 con
movegen 6502). Profondità effective raggiunte: ~3 a 5 s, ~4–5 a 60 s.
**Assunzione, non misura**: l'NPS reale dipende dalla posizione; il cap a nodi
è una approssimazione lineare del tempo su hardware.

Adjudicazione: materiale (P=100/N=300/B=300/R=500/Q=900) oltre ±500 cp dopo il
ply 50 chiude la partita. `DUMP_SYNC=1` verifica a ogni ply che la posizione
dell'harness coincida con quella di python-chess.

## Risultato sintetico (game1/game2, velocità PC, 5 s)

| Partita | Bianco | Nero | Risultato | Durata |
|---------|--------|------|-----------|--------|
| game1 | Colossus Chess 2026 | Chess 2026 | **1-0** (matto, 35 mosse) | ~2.5 min |
| game2 | Chess 2026 | Colossus Chess 2026 | **0-1** (matto, 38 mosse) | ~3.5 min |

Colossus vince entrambe. Chess 2026 ha aperto sempre da libro (c6/d5 da nero in
game1; da bianco in game2 1.e4 e5 2.Cf3 Cc6 3.Ac4 Cf6 4.De2, Vienna), poi ha
giocato la ricerca (profondità 8 + quiescenza 6, come nel menu C64). Tipico
andamento: Chess 2026 resta in partita fino alla mezzogioco, poi Colossus
(NNUE + ricerca molto più profonda sul PC) converte il vantaggio posizionale
in attacco al re.

**Caveat hardware**: il Chess 2026 testato qui gira su PC e completa la
profondità 8 in 1-3 s; sul C64 reale a 1 MHz la stessa profondità richiede
decine di secondi. La forza misurata è quindi un massimo per il motore C64,
non la forza reale su hardware.

## Campagna A/B a tempo C64 simulato (5/10/30/60 s)

Avversario: Colossus Chess 2026d (NNUE), Threads=1 Hash=64, `go movetime`.
Bianco/nero alternati per coppia di tempi. Partite segnate **BUG** sono
annullate per il rifiuto intermittente di mosse legali da parte dell'harness
(vedi sotto), non conteggiate nelle medie.

### Baseline (720e07d) — 0 vittorie, 0 patte, 9 sconfitte valide

| Partita | Tempo | Risultato | Primo danno (\|mat\|≥300) | \|mat\| finale |
|---------|-------|-----------|--------------------------|----------------|
| base_5s_colw | 5s | 1-0 COL (adj +800, ply 50) | ply 13 | 800 |
| base_5s_c64w | 5s | 0-1 (adj −1300, ply 50) | ply 16 | 1300 |
| diag_base_5s_1 | 5s | 1-0 COL (matto, ply 45) | ply 16 | 900 |
| diag_base_5s_2 | 5s | 1-0 COL (matto, ply 31) | ply 13 | 500 |
| diag_base_5s_3 | 5s | 1-0 COL (adj +900, ply 50) | ply 13 | 900 |
| base_10s_colw | 10s | 1-0 COL (matto, ply 49) | ply 9 | 400 |
| base_10s_c64w | 10s | 0-1 (matto, ply 36) | ply 13 | 600 |
| base_30s_colw | 30s | 1-0 COL (matto, ply 39) | ply 17 | 1100 |
| base_60s_c64w | 60s | 0-1 (matto, ply 48) | ply 16 | 1100 |
| base2_5s_×2 | 5s | **BUG** (rejected b7c6/c1a3) | — | — |

### Con potature (reverse futility + futility d1 + history d2) — 0 vittorie, 0 patte, 10 sconfitte valide

| Partita | Tempo | Risultato | Primo danno (\|mat\|≥300) | \|mat\| finale |
|---------|-------|-----------|--------------------------|----------------|
| prune_5s_colw | 5s | 1-0 COL (matto, ply 47) | ply 16 | 200 |
| prune_5s_c64w | 5s | 0-1 (matto, ply 38) | ply 24 | 700 |
| prune2_5s_colw | 5s | 1-0 COL (matto, ply 25) | ply 23 | 200 |
| prune2_5s_c64w | 5s | 0-1 (matto, ply 30) | ply 15 | 600 |
| diag_prune_5s_4 | 5s | 0-1 (matto, ply 54) | ply 26 | 300 |
| diag_prune_5s_5 | 5s | 0-1 (matto, ply 54) | ply 13 | 900 |
| prune_10s_c64w | 10s | 0-1 (matto, ply 48) | ply 22 | 800 |
| prune2_10s_colw | 10s | 1-0 COL (matto, ply 49) | ply 25 | 600 |
| prune_30s_colw | 30s | 1-0 COL (adj +600, ply 51) | ply 9 | 600 |
| prune_60s_c64w | 60s | 0-1 (adj −600, ply 50) | ply 31 | 600 |
| prune_10s_colw | 10s | **BUG** (rejected g7f5) | — | — |

### Lettura

- **V/D/L invariato (0 vittorie)**: contro un motore NNUE 2026 il gap di forza
  non si recupera con tre potature di ricerca; nessuna partita competitiva
  raggiunta nemmeno a 60 s (~60k nodi, depth 4–5).
- **Sopravvivenza migliorata in modo misurabile**: primo danno materiale medio
  **14.0 → 20.4 ply** (+46%); \|mat\| finale medio **744 → 550 cp** (−26%).
- A 60 s la baseline era già sotto −800 cp al ply 9; con le potature la partita
  era in equilibrio (+100) fino al ply ~31 e ha finito −600 all'adjudicazione.
- Risparmio nodi misurato su posizioni di test: −57% (posizione A, stessa
  mossa), −3% (posizione B, mossa diversa): a parità di tempo il motore vede
  ~2× albero in posizione aperte.

### Bug noto: rifiuto intermittente di mosse legali (~1/300 ply)

In ~1000 ply complessivi l'harness ha risposto `illegal` a 3 mosse legali
(verificate con replay pulito e DUMP_SYNC corretto: board/lato/arrocco/re
identici). Avviene sia con la baseline sia con le potature, sempre subito dopo
il `think()+commit` dell'harness stesso; non si è riprodotto in 5 partite
dedicate con dump diagnostico attivo. Sospetto: stato globale sporco nel
percorso movegen C dell'host (il PRG C64 usa il movegen 6502 in `gen6502.s`,
quindi l'evento non tocca il binario C64). Impatto: 3 partite annullate (non
conteggiate) nelle statistiche.

## Contenuti

- `colossus-linux.patch` — patch su MartinPBryant/ColossusChess (commit 54371da)
  per compilare Colossus Chess 2026d su Linux con GCC: shim `ColossusChess/shim/`
  (windows.h ecc.), fix MSVC→GCC (goto/inizializzazioni in Brain.cpp, SEH rimosso
  in SearchNormal.cpp, inline rimosso in BitBoard.cpp per l'emissione dei simboli,
  ui64→ULL in Polyglot, NNUE caricate da file invece che da risorse, `fopen_s`
  shim con precedenza corretta).
- `c64harness.c` — harness PC per il motore di Chess 2026: compila `src/chess.c` +
  `src/book.c` invariati ed espone un mini-protocollo su stdin/stdout
  (`new`, `move <uci>`, `go`, `fen`, `dump`, `state`, `quit`). `go` usa prima il
  libro (stesso `book_probe()` del PRG) e poi `think(8, 0, &score)` con
  `thinkSeconds=5`, `quiesceMax=6`.
- `driver.py` — driver del match (python-chess): avvia Colossus via UCI
  (`go movetime 5000`), sincronizza le posizioni (verifica FEN completa a ogni ply
  con `DUMP_SYNC=1`), logga SAN+UCI+tempi, rileva matto/stallo/50 mosse/ripetizione,
  salva PGN + log.
- `game1.pgn` / `game1.pgn.log`, `game2.pgn` / `game2.pgn.log` — le due partite.

## Riprodurre la build di Colossus

```sh
git clone https://github.com/MartinPBryant/ColossusChess   # @54371da
cd ColossusChess/ColossusChess
git apply ../colossus-linux.patch
ln -s BitBoard.h bitboard.h; ln -s Engine.h engine.h; ln -s GlobalTypes.h globaltypes.h
cp ColossusChessNNUEv2-*.bin /percorso/dell'eseguibile/   # 13 file (pezzi 8..32), 197440 byte
FLAGS="-O2 -DNDEBUG -std=c++17 -pthread -mavx2 -mbmi -mbmi2 -mpopcnt -mlzcnt \
       -fpermissive -Ishim -I. -include shim/windows.h -w"
for f in BitBoard Brain Engine NNUE Polyglot SearchMate SearchNormal SearchPerft \
         UGI Utilities main; do g++ $FLAGS -c $f.cpp -o /tmp/$f.o & done; wait
g++ $FLAGS -ISYZYGYPYRRHIC -c SYZYGYPYRRHIC/tbprobe.cpp -o /tmp/tbprobe.o
g++ -O2 -pthread -o colossus /tmp/{BitBoard,Brain,Engine,NNUE,Polyglot,SearchMate,\
SearchNormal,SearchPerft,UGI,Utilities,main,tbprobe}.o
```

Note: senza `-DNDEBUG` la ricerca abortisce su un assert di Syzygy
(`EndgameTablebasesPiecesFound >= 4`); inviare `quit` a motore in ricerca causa
una race sul cleanup della TT (benigno per l'uso da driver).

## Riprodurre il match

```sh
gcc -O2 -I../../src -o c64harness c64harness.c ../../src/chess.c ../../src/book.c
pip install python-chess
# velocita' PC piena (game1/game2):
python3 driver.py game1.pgn                 # Colossus bianco
python3 driver.py game2.pgn --c64-white     # Chess 2026 bianco
# tempo C64 simulato (es. 30 s) con sincronizzazione posizioni:
export C64_NPS=1000 DUMP_SYNC=1
CHESS2026_MOVETIME=30 python3 driver.py base_30s_colw.pgn
```

`driver.py` accetta `--movetime MS` (movetime di Colossus), `--adj-ply N`,
`--adj-cp CP` (soglie di adjudicazione) e usa l'ambiente `HARNESS` per il
percorso dell'eseguibile. Le partite A/B sono state giocate con
`CHESS2026_MOVETIME` pari a 5/10/30/60 sull'harness e lo stesso `--movetime`
su Colossus.

## Stato / da riprendere

- Campagna A/B completata (20 partite valide a 5/10/30/60 s + 2 a velocità PC).
  Possibili follow-up: più campioni per significatività statistica (il segnale
  "sopravvivenza" è coerente ma 9-10 partite per braccio sono poche); debug del
  rifiuto intermittente (riproduzione con replay post-search); valutazione di
  una valutazione posizionale più ricca ora che CODE/EVALCODE hanno margini.
