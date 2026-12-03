# Match: Colossus Chess 2026 vs Chess 2026 (motore del PRG C64)

Test svolto in sandbox Linux (5 core, 6 GB RAM), 5 secondi per mossa
per entrambi (equivalente dell'impostazione "5 SEC" del menu di Chess 2026).

## Risultato sintetico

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
python3 driver.py game1.pgn                 # Colossus bianco
python3 driver.py game2.pgn --c64-white     # Chess 2026 bianco
```

## Stato / da riprendere

- Match completato su 2 partite (5 s/mossa). Possibili follow-up:
  partite a tempi più lunghi (10/30 s); introspezione di dove Chess 2026 perde
  l'aggancio; eventuale commento con i risultati sulla PR #1.
