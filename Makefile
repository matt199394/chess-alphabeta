# CHESS 2026 - Commodore 64 (cc65)
#
#   make        -> scacchi64.prg
#   make clean

CC65     = cl65
C64FLAGS = -t c64 -Oirs -DUSE_ASM_MOVEGEN -C c64-chess.cfg -Wl -D,__STACKSIZE__=0x1000

all: scacchi64.prg

# main_c64 senza -Oi: l'inline agressivo gonfia il codice UI oltre il
# limite di MAIN ($8800, vedi c64-chess.cfg). Il modulo non e' nel
# percorso critico; chess.c (motore) resta compilato con -Oirs.
build/main_c64.o: src/main_c64.c src/chess.h src/charset_img.h src/font_writer.h
	mkdir -p build
	$(CC65) -t c64 -Ors -DUSE_ASM_MOVEGEN -c -o $@ src/main_c64.c

scacchi64.prg: src/chess.c src/main_c64.c src/book.c src/gen6502.s src/crt0-chess.s src/chess.h src/book.h src/charset_img.h build/main_c64.o
	mkdir -p build
	$(CC65) $(C64FLAGS) -m build/c64.map -o $@ src/crt0-chess.s src/chess.c src/book.c src/gen6502.s build/main_c64.o

clean:
	rm -f scacchi64.prg chess-test.prg
	rm -rf build buildtest
	rm -f src/*.o

# Build di verifica AI vs AI (TEST_AIVSAI): salta title e menu e avvia
# subito AI1 (bianco) vs AI2 (nero) entrambe a livello HARD. Utile per
# girare il gioco automatico su VICE (x64sc -warp -limitcycles ...):
# il gioco normale resta invariato.
testai:
	mkdir -p buildtest
	$(CC65) -t c64 -Ors -DUSE_ASM_MOVEGEN -DTEST_AIVSAI -c -o buildtest/main_c64.o src/main_c64.c
	$(CC65) $(C64FLAGS) -DTEST_AIVSAI -m buildtest/c64.map -o chess-test.prg src/crt0-chess.s src/chess.c src/book.c src/gen6502.s buildtest/main_c64.o

.PHONY: all clean testai
