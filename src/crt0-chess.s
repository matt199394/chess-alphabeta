; Startup code per CHESS 2026 (derivato da crt0.s cc64 V2.19).
; Unica differenza dal crt0 cc65: lo stack del C non parte a
; __MAIN_START__ + __MAIN_SIZE__ ($8800, dove ora c'e' il charset)
; ma a __CSTACK_TOP__ ($D000): cresce verso il basso dentro
; $C000-$CFFF, RAM libera sotto l'I/O e fuori dal file PRG. Deve
; restare SOPRA lo schermo ($BC00-$BFFF): con top = $C000 la prima
; push scriverebbe a $BFFF, sull'ultima riga dello schermo. Il
; programma puo' cosi' usare tutto lo spazio fino a $8800 senza
; comprimere lo stack.

        .export         _exit
        .export         __STARTUP__ : absolute = 1      ; Mark as startup

        .import         initlib, donelib
        .import         zerobss, callmain
        .import         BSOUT
        .import         __MAIN_START__, __MAIN_SIZE__   ; Linker generated
        .import         __CSTACK_TOP__                  ; from configure file
; Status word del BASIC (ST e' stato rimosso dal runtime cc65):
; _exit ci scrive il codice di ritorno di main().
ST              :=      $90

        .include        "zeropage.inc"
        .include        "c64.inc"


; ------------------------------------------------------------------------
; Startup code

.segment        "STARTUP"

Start:

; Switch off the BASIC ROM.

        lda     $01
        sta     mmusave         ; Save the memory configuration
        and     #$F8
        ora     #$06            ; Enable Kernal+I/O, disable BASIC
        sta     $01

        tsx
        stx     spsave          ; Save the system stack ptr

; Save space by putting some of the start-up code in the ONCE segment,
; which can be re-used by the BSS segment, the heap and the C stack.

        jsr     init

; Clear the BSS data.

        jsr     zerobss

; Push the command-line arguments; and, call main().

        jsr     callmain

; Back from main() [this is also the exit() entry]. Run the module destructors.

_exit:  pha                     ; Save the return code on stack
        jsr     donelib

; Copy back the zero-page stuff.

        ldx     #zpspace-1
L2:     lda     zpsave,x
        sta     sp,x
        dex
        bpl     L2

; Place the program return code into BASIC's status variable.

        pla
        sta     ST

; Restore the system stuff.

        ldx     spsave
        txs                     ; Restore stack pointer
        ldx     mmusave
        stx     $01             ; Restore memory configuration

; Back to BASIC.

        rts


; ------------------------------------------------------------------------

.segment        "ONCE"

init:

; Save the zero-page locations that we need.

        ldx     #zpspace-1
L1:     lda     sp,x
        sta     zpsave,x
        dex
        bpl     L1

; Set up the stack.

        lda     #<__CSTACK_TOP__
        ldx     #>__CSTACK_TOP__
        sta     sp
        stx     sp+1            ; Set argument stack ptr

; Switch to the second charset.

        lda     #14
        jsr     BSOUT

; Call the module constructors.

        jmp     initlib


; ------------------------------------------------------------------------
; Data

.segment        "INIT"

mmusave:.res    1
spsave: .res    1
zpsave: .res    zpspace
