#!/usr/bin/env python3
"""Match: Colossus Chess 2026 (UCI) vs Chess 2026 (harness PC del chess.c C64).

Uso:
  python3 driver.py <pgn> [--c64-white] [--movetime MS] [--adj-ply N] [--adj-cp CP]

Ambiente:
  HARNESS   percorso dell'harness (default /tmp/match/c64harness)
  DUMP_SYNC se impostata, verifica a ogni ply che la posizione dell'harness
            coincida con quella di python-chess (board, lato, arrocco, re)

Colossus pensa --movetime millisecondi per mossa. Il log viene flushato a ogni
ply; l'adjudicazione chiude la partita quando il vantaggio di materiale supera
--adj-cp centipioni dopo --adj-ply semimosse.

Emulazione C64: l'harness limita la ricerca a C64_NPS * movetime nodi
(export C64_NPS, default 400), per simulare la velocita' del C64 reale.
"""
import subprocess, sys, time, os, chess, chess.pgn

def argval(flag, default):
    a = sys.argv[2:]
    if flag in a:
        return a[a.index(flag) + 1]
    return default

MOVETIME_MS = int(argval("--movetime", "5000"))
ADJ_PLY = int(argval("--adj-ply", "50"))
ADJ_CP = int(argval("--adj-cp", "500"))
GAME_FILE = sys.argv[1] if len(sys.argv) > 1 else "/tmp/match/game.pgn"
HARNESS = os.environ.get("HARNESS", "/tmp/match/c64harness")

def material(board):
    """materiale (bianco - nero) in centipioni, pedone=100."""
    val = {chess.PAWN: 100, chess.KNIGHT: 300, chess.BISHOP: 300,
           chess.ROOK: 500, chess.QUEEN: 900}
    m = 0
    for sq, pc in board.piece_map().items():
        v = val.get(pc.piece_type, 0)
        m += v if pc.color == chess.WHITE else -v
    return m

def colossus_is_white():
    return "--c64-white" not in sys.argv[2:]

class Colossus:
    def __init__(self):
        self.p = subprocess.Popen(["/tmp/colossus"], cwd="/tmp",
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.cmd("uci"); self.expect("uciok")
        self.cmd("isready"); self.expect("readyok")
        self.cmd("setoption name Threads value 1")
        self.cmd("setoption name Hash value 64")
    def cmd(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()
    def expect(self, tok):
        while True:
            l = self.p.stdout.readline()
            if not l: raise RuntimeError("colossus died")
            if tok in l: return l
    def newgame(self):
        self.cmd("ucinewgame"); self.cmd("isready"); self.expect("readyok")
    def move(self, board):
        self.cmd("position startpos moves " + " ".join(m.uci() for m in board.move_stack))
        self.cmd("go movetime %d" % MOVETIME_MS)
        t0 = time.time()
        while True:
            l = self.p.stdout.readline()
            if not l: raise RuntimeError("colossus died in search")
            if l.startswith("bestmove"):
                return l.split()[1], time.time() - t0
    def quit(self):
        try:
            self.cmd("quit"); self.p.wait(timeout=5)
        except Exception:
            self.p.kill()

class C64:
    def __init__(self):
        self.p = subprocess.Popen([HARNESS],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        self.cmd("new")
    def cmd(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()
        r = self.p.stdout.readline().strip()
        return r
    def move(self, board):
        t0 = time.time()
        r = self.cmd("go")
        parts = r.split()
        return parts, time.time() - t0
    def quit(self):
        try:
            self.cmd("quit"); self.p.wait(timeout=5)
        except Exception:
            self.p.kill()

def play_game(col_white):
    col = Colossus(); c64 = C64()
    board = chess.Board()
    col.newgame()
    names = {True: "Colossus Chess 2026", False: "Chess 2026 (C64 engine)"}
    log = open(GAME_FILE + ".log", "w")
    log.write("Colossus Chess 2026 (white=%s) vs Chess 2026 C64 engine, %dms/mossa, cap C64 = %s nodi/s\n"
              % (col_white, MOVETIME_MS, os.environ.get("C64_NPS", "400 (default harness)")))
    result = None
    reason = None
    while True:
        white_to_move = board.turn == chess.WHITE
        if (white_to_move == col_white):
            uci, dt = col.move(board)
            src = "COL"
            tag = "best"
            mv = chess.Move.from_uci(uci)
            ok = mv in board.legal_moves
        else:
            parts, dt = c64.move(board)
            src = "C64"
            if parts[0] == "nomoves":
                if board.is_checkmate(): result = "0-1" if col_white else "1-0"; reason = "checkmate"
                else: result = "1/2-1/2"; reason = "stalemate"
                break
            if parts[0] in ("nomove",):
                result = "1/2-1/2"; reason = "c64 no move (abort?)"; break
            tag = parts[0]; uci = parts[1]
            mv = chess.Move.from_uci(uci)
            ok = mv in board.legal_moves
        if not ok:
            log.write("ILLEGAL MOVE by %s (%s): %s\n" % (src, names[white_to_move == col_white], uci))
            result = "1/2-1/2"; reason = "illegal move %s by %s" % (uci, src); break
        san = board.san(mv)
        board.push(mv)
        if src != "C64":
            r = c64.cmd("move " + uci)
            if r != "ok":
                log.write("C64 harness rejected %s (%s)\n" % (uci, r))
                result = "1/2-1/2"; reason = "c64 rejected %s" % uci; break
        if os.environ.get("DUMP_SYNC"):
            rows = []
            for r in range(7, -1, -1):
                row = ""
                for f in range(8):
                    pc = board.piece_at(chess.square(f, r))
                    row += (pc.symbol() if pc else ".")
                rows.append(row)
            fen = c64.cmd("fen")
            parts = fen.split()
            wkf = board.king(chess.WHITE); bkf = board.king(chess.BLACK)
            want_kings = "%d/%d" % (chess.square_file(wkf) + (chess.square_rank(wkf) * 16),
                                    chess.square_file(bkf) + (chess.square_rank(bkf) * 16))
            got_kings = parts[-1].split("=")[1]
            want_castle = set(board.fen().split()[2]) - {"-"}
            got_castle = set(fen.split("[")[1].split("]")[0])
            want_pos = board.board_fen()
            if parts[0] != want_pos or parts[1] != board.fen().split()[1] \
               or want_castle != got_castle or want_kings != got_kings:
                log.write("DESINC: ply=%d uci=%s\n want=%s | %s | K%s cast=%s\n  got=%s\n" % (
                    board.ply(), uci, board.board_fen(), board.fen().split()[1], want_kings, want_castle, fen))
                result = "1/2-1/2"; reason = "position desync at ply %d after %s" % (board.ply(), uci); break
        log.write("%2d. %-6s %-4s %-6s %6.1fs mat=%+d%s\n" % (
            board.fullmove_number, ("..." if not white_to_move else "") + san, src, uci, dt,
            material(board), " [book]" if (src == "C64" and tag == "book") else ""))
        log.flush()
        print("%2d. %-8s %-4s %6.1fs mat=%+d" % (board.fullmove_number, san, src, dt, material(board)), flush=True)
        if board.is_game_over(claim_draw=True):
            if board.is_checkmate():
                result = "1-0" if col_white else "0-1"; reason = "checkmate"
            else:
                result = "1/2-1/2"
                reason = ("stalemate" if board.is_stalemate() else
                          "threefold" if board.can_claim_threefold_repetition() else
                          "50-move" if board.can_claim_fifty_moves() else
                          "insufficient material" if board.is_insufficient_material() else "game over")
            break
        if board.ply() >= ADJ_PLY and abs(material(board)) >= ADJ_CP:
            w = material(board) > 0
            result = ("1-0" if col_white else "0-1") if w else ("0-1" if col_white else "1-0")
            reason = "adjudicazione: materiale %+d cp al ply %d" % (material(board), board.ply())
            break
    log.write("RESULT: %s (%s)\n" % (result, reason))
    log.close()
    print("RESULT:", result, "-", reason, flush=True)
    col.quit(); c64.quit()

    game = chess.pgn.Game()
    game.headers["White"] = names[True] if col_white else names[False]
    game.headers["Black"] = names[False] if col_white else names[True]
    game.headers["Result"] = result
    game.headers["TimeControl"] = "%dms/move" % MOVETIME_MS
    game.headers["Emulation"] = "C64_NPS=%s" % os.environ.get("C64_NPS", "400 (default)")
    node = game
    for mv in board.move_stack:
        node = node.add_variation(mv)
    with open(GAME_FILE, "w") as f:
        print(game, file=f, end="\n\n")
    return result, reason

if __name__ == "__main__":
    col_white = not ("--c64-white" in sys.argv[2:])
    play_game(col_white)
    sys.exit(0)
