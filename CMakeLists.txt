cmake_minimum_required(VERSION 3.20)
project(vcpu_sim C)

# ---------------------------------------------------------------------------
#  vcpu_sim — simulatore di CPU vettoriale + toolchain, e i sorgenti .vasm
#  che ci girano sopra decomposti in target.
#
#  Il Makefile continua a esistere e a costruire il solo eseguibile C in
#  build/: i due build non si pestano i piedi finche' CMake sta in un'altra
#  cartella (`cmake -B out`, vedi docs/manual.md §2.2).
#
#  Quello che si ottiene qui e non li':
#    - i .vinc sono librerie di INTERFACCIA, quindi la cartella degli include
#      viaggia con la dipendenza invece di essere riscritta in ogni comando;
#    - le pipeline di asm/ld non stanno piu' scritte a mano in un commento
#      nell'intestazione di ogni test;
#    - le invarianti di regressione (§4 dell'handoff) sono test di ctest.
# ---------------------------------------------------------------------------

set(CMAKE_C_STANDARD 11)
add_compile_options(-Wall -Wextra)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# --- la toolchain in C ------------------------------------------------------
#
# Un solo target, come il Makefile. Dividere anche il C in librerie richiede
# prima di sistemare i confini degli header — assemble() e' dichiarata in
# vcpu.h, assemble_object() in toolchain.h, ma stanno tutte e due in
# assembler.c, che un header proprio non ce l'ha (§5 dell'handoff).
add_executable(vcpu_sim
  src/vcpu.c
  src/devices.c
  src/machine.c
  src/mondo.c
  src/toolchain.c
  src/locator.c
  src/assembler.c
  src/main.c)
target_include_directories(vcpu_sim PRIVATE include)
target_link_libraries(vcpu_sim PRIVATE m)

# vc, il compilatore di VC (27/12/2026, §3.126; docs/proposta-vc.md). Un
# eseguibile a parte: non ha bisogno della macchina, e scrive un .vasm che poi
# passa da `vcpu_sim asm` come gli altri (cmake/vc.cmake). Un file per fase.
add_executable(vc
  src/vc/lex.c
  src/vc/parse.c
  src/vc/types.c
  src/vc/lower.c
  src/vc/leggi.c
  src/vc/passi.c
  src/vc/verifica.c
  src/vc/esegui.c
  src/vc/backend.c
  src/vc/main.c)

include(cmake/vasm.cmake)
include(cmake/vc.cmake)
enable_testing()

# ---------------------------------------------------------------------------
#  I tre strati, e questo file non sa altro di loro che il nome (§3.24).
#
#    hal/      lo strato che conosce la macchina, e il solo
#    generic/  tutto cio' che non usa lo scheduler: code, pool, timeout, il
#              formato dei messaggi. Si solleva in un progetto senza RTOS,
#              purche' fornisca irq_save e irq_restore
#    rtos/     cio' che USA lo scheduler: il kernel, i servizi che bloccano
#              i task, la demo
#
#  hal/ e generic/ NON stanno sotto rtos/, e il criterio e' letterale: un
#  modulo e' rtos se nomina un simbolo del kernel. Applicato ai simboli veri
#  da' una partizione senza residui, e ogni gruppo la argomenta nel proprio
#  CMakeLists invece che qui.
#
#  L'ordine e' un ordine topologico del DAG e non e' negoziabile: in CMake un
#  target dev'essere definito prima di essere nominato.
#
#  E DAL 14/09/2026 L'HAL ENTRA IN DUE TEMPI (§3.63), perche' il DAG lo impone:
#
#      hal/interface   il porto del marcatore (marker.vinc)
#          |                  il catalogo generato lo include
#      vinc_marks  ->  vasm_config(marks)
#          |                  ...e da li' prende il -D MARKS
#      hal/impl        ctx_restore, che ora porta un tag sotto .ifdef
#
#  Non e' un ciclo: l'INTERFACCIA dell'HAL sta sotto al catalogo,
#  l'IMPLEMENTAZIONE sopra. Finche' l'HAL non aveva tag le due meta' potevano
#  entrare insieme, e infatti `add_subdirectory(hal)` le aggiungeva tutte e
#  due. Adesso no, e scriverlo qui e' l'unico modo di far vedere che sono due
#  posizioni diverse dello stesso ordine topologico -- la regola che
#  hal/CMakeLists.txt gia' dichiarava per conto suo: «l'interfaccia viene
#  prima, sempre».
# ---------------------------------------------------------------------------
add_subdirectory(hal/interface)

# ---------------------------------------------------------------------------
#  Il catalogo delle misure: marks.conf -> un .vinc GENERATO.
#
#  La sorgente e' marks.conf, e l'interfaccia che i programmi includono nasce
#  da li'. Cosi' i nomi che lo strumento mostra e gli .equ che il programma usa
#  sono lo STESSO file, e non due che devono restare d'accordo -- il difetto che
#  il 12/09/2026 ha fatto sparire un task intero da traccia.html.
#
#  A tempo di CONFIGURE e non con un add_custom_command: il .vinc dev'essere sul
#  disco prima che qualunque vasm_object lo dichiari fra i propri INTERFACES, e
#  un artefatto generato durante la build arriverebbe troppo tardi per il
#  DEPENDS. CMAKE_CONFIGURE_DEPENDS fa rifare il configure quando il catalogo
#  cambia, quindi il generato non resta indietro.
# ---------------------------------------------------------------------------
set(MARKS_CONF ${CMAKE_SOURCE_DIR}/marks.conf)
set(MARKS_DIR  ${VASM_BINARY_DIR}/marks)
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env python3 ${CMAKE_SOURCE_DIR}/tools/marks.py
          generate ${MARKS_CONF} -o ${MARKS_DIR}/marks/marks.vinc
  RESULT_VARIABLE _marks_rc OUTPUT_VARIABLE _marks_out ERROR_VARIABLE _marks_err)
if(NOT _marks_rc EQUAL 0)
  message(FATAL_ERROR "marks.conf: ${_marks_err}")
endif()
message(STATUS "marks: ${_marks_out}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MARKS_CONF})

vasm_interface(vinc_marks
  DIR        ${MARKS_DIR}
  HEADERS    marks/marks.vinc
  INTERFACES vinc_hal)          # il generato include hal/marker.vinc

# ---------------------------------------------------------------------------
#  La configurazione STRUMENTATA (13/09/2026, §3.47).
#
#  Un nome solo per cio' che significa "con il marcatore dentro", dichiarato
#  qui e nominato da ogni libreria che ha dei tag. Le due cose viaggiano in
#  coppia e non e' un caso: il sorgente strumentato include il catalogo
#  generato, che include hal/marker.vinc. Ripeterle libreria per libreria
#  sarebbe la ripetizione che marks.conf esiste per togliere, un piano piu' su.
#
#  Perche' a COMPILE-TIME e non con l'interruttore a runtime (--marks): con
#  quello le istruzioni dei tag si eseguono comunque -- e' il registratore a
#  tacere, non il programma -- quindi i valori attesi che dipendono dai cicli
#  non tornerebbero mai piu'. Misurato: bastano DICIOTTO istruzioni in tutto un
#  programma per spostarne uno.
# ---------------------------------------------------------------------------
vasm_config(marks DEFINES MARKS INTERFACES vinc_marks)

# LA VIA VELOCE DEL SUPER TASK (08/10/2026, §3.86): il banco alternativo dei
# registri. La linka solo chi la chiede (CONFIG banco), cosi' tutti gli altri
# programmi restano identici al ciclo. Le regole che impone stanno in hal.vinc.
vasm_config(banco DEFINES BANCO)

# IL CPUOMETRO (11/10/2026, §3.88): l'idle che genera l'onda quadra. Vuole il
# catalogo delle marche per il canale, ma NON i tag del kernel: nessuna
# libreria ha questa configurazione, quindi chi la chiede linka quelle pulite e
# l'unica cosa che cambia e' l'idle.
vasm_config(cpuometro DEFINES CPUOMETRO INTERFACES vinc_marks)

# L'altra meta' dell'HAL: qui e non prima, perche' lib_hal dichiara
# `CONFIGS marks` e quel target nasce nella riga sopra. Vedi il riquadro in
# testa a `add_subdirectory(hal/interface)`.
add_subdirectory(hal/impl)

add_subdirectory(generic)
add_subdirectory(rtos)
# Ramo `scalare` (27/12/2026, §3.122): dsp/ e altimetro/ restano su master.

# ---------------------------------------------------------------------------
#  Cio' che non e' l'RTOS: gli esempi del simulatore.
#
#  linked/multi e' l'esempio di piu' moduli linkati insieme, e resta l'unico
#  abitante di linked/ da quando linked/scheduler e' diventato tre cartelle di
#  primo livello. Insieme a standalone/ starebbe bene sotto un examples/: e'
#  aperto e non blocca.
# ---------------------------------------------------------------------------
vasm_object(multi_main  SOURCE ${CMAKE_SOURCE_DIR}/linked/multi/main.vasm)
vasm_object(multi_saxpy SOURCE ${CMAKE_SOURCE_DIR}/linked/multi/saxpy.vasm)
vasm_program(multi      OBJECTS multi_main multi_saxpy)

# ---------------------------------------------------------------------------
#  Le invarianti di regressione — §4 di docs/stato-lavori.md.
#  Da qui in avanti "verificare che nulla si sia rotto" e' `ctest`.
# ---------------------------------------------------------------------------
# --vettoriale (§3.123): nel ramo scalare le CPU nascono senza unita'
# vettoriale, e i programmi che la usano la chiedono. Vale per tutti i test
# qui sotto che portano l'opzione.
vasm_check(saxpy      MODE STATS EXPECT "17 40 94"  ARGS --vettoriale
           SOURCE ${CMAKE_SOURCE_DIR}/standalone/saxpy.vasm)
vasm_check(multi      MODE STATS EXPECT "18 40 95"  PROGRAM multi ARGS --vettoriale)

# scheduler_demo RITIRATO il 07/09/2026 insieme alla sua invariante (97/64, poi
# 98/65): verificava l'alternanza al tick, che con lo scheduler a priorita' non
# e' piu' il comportamento atteso. Il suo posto lo prende test_scheduler, il cui
# vasm_check sta in rtos/test/ -- accanto al programma che lo produce, come tutti
# quelli nati dopo §3.24.

vasm_check(proc       MODE DUMPS EXPECT "100 200 300"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_proc.vasm)

# .macro/.endmacro (14/09/2026, §3.65). Cinque numeri tutti DERIVABILI a mano, e
# non e' pignoleria: un test del linguaggio che dipendesse dai cicli
# misurerebbe la macchina invece dell'assembler. Il quinto (42) e' quello che
# conta di piu' -- dice che una macro dal corpo VUOTO si espande in zero
# istruzioni, che e' la ragione per cui il marcatore usa macro e non procedure.
vasm_check(macro      MODE DUMPS EXPECT "15 25 75 35 42"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_macro.vasm)

# test_costanti — UNA .equ DOVE SI LEGGE UN NUMERO (14/10/2026, §3.91).
# .word, .float e fli leggevano un nome come 0, in silenzio. Due volte, perche'
# i due assemblatori -- a file singolo e a oggetti -- hanno ciascuno il suo
# .word e il suo .float. Visti rossi tutti e due con l'assembler di prima:
# "0 7 0 0 1.5 0 0". I numeri, a mano, nel sorgente.
vasm_check(costanti   MODE DUMPS EXPECT "20 7 -3 20 1.5 20 5"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_costanti.vasm)
vasm_object(t_costanti SOURCE ${CMAKE_SOURCE_DIR}/tests/test_costanti.vasm)
vasm_program(test_costanti OBJECTS t_costanti)
vasm_check(costanti_obj MODE DUMPS EXPECT "20 7 -3 20 1.5 20 5"
           PROGRAM test_costanti)

# test_espressioni — LA .equ COME ESPRESSIONE TIPIZZATA (14/10/2026, §3.92).
# Le regole del C, piu' la divisione intera con resto come errore. Diciassette
# numeri derivati a mano nel sorgente; due volte, come test_costanti. Visto
# rosso con l'assembler di prima, che si ferma alla prima .equ float. I casi
# d'errore sono in §3.92, provati a mano: vasm_check non verifica un
# assemblaggio fallito, ma add_test con PASS_REGULAR_EXPRESSION si' (le
# posizioni qui sotto). Farne dei test e' aperto.
set(_espr "14 47 5 6 -17 32 16 -8 6 15 5 -1 6 1.25 8 1.25 11")
vasm_check(espressioni MODE DUMPS EXPECT "${_espr}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_espressioni.vasm)
vasm_object(t_espressioni SOURCE ${CMAKE_SOURCE_DIR}/tests/test_espressioni.vasm)
vasm_program(test_espressioni OBJECTS t_espressioni)
vasm_check(espressioni_obj MODE DUMPS EXPECT "${_espr}"
           PROGRAM test_espressioni)

# LE POSIZIONI NEGLI ERRORI (14/10/2026, §3.93). Due sorgenti che devono
# assemblare MALE, e il messaggio deve dire file, riga e la catena: un errore
# due include piu' in basso, e un errore del pass 2 nel corpo di una macro
# definita in un include. Su tutte e due le strade. Visti rossi con
# l'assembler di prima, che diceva "line 19" (8 + 4 + 7: le righe dei tre
# file sommate) e "instr 2", senza file.
set(_pos_inc "b_rotto[.]vinc:7: [.]equ X: divisione intera con resto.*incluso da [^\n]*a_rotto[.]vinc:4.*incluso da [^\n]*errore_include[.]vasm:8")
set(_pos_mac "macro_rotta[.]vinc:5: fli: 'NESSUNO'.*incluso da [^\n]*errore_macro[.]vasm:8.*nell'espansione della macro 'SBAGLIA', chiamata da [^\n]*errore_macro[.]vasm:12")
foreach(caso include macro)
  add_test(NAME posizioni_${caso}
           COMMAND vcpu_sim ${CMAKE_SOURCE_DIR}/tests/posizioni/errore_${caso}.vasm)
  add_test(NAME posizioni_${caso}_obj
           COMMAND vcpu_sim asm ${CMAKE_SOURCE_DIR}/tests/posizioni/errore_${caso}.vasm
                   -o ${CMAKE_BINARY_DIR}/posizioni_${caso}.vo)
endforeach()
set_tests_properties(posizioni_include posizioni_include_obj PROPERTIES
                     PASS_REGULAR_EXPRESSION "${_pos_inc}")
set_tests_properties(posizioni_macro posizioni_macro_obj PROPERTIES
                     PASS_REGULAR_EXPRESSION "${_pos_mac}")

# test_space — .space NOME E .word OLTRE I 32 BIT (22/10/2026, §3.96). .space
# leggeva un nome come 0 (atoll), .word buttava via i 32 bit alti. Due volte,
# come test_costanti. Visto rosso con l'assembler di prima: "0 8 -1 -1
# -2147483648", su tutte e due le strade. I casi d'errore in tests/errori/, su
# tutte e due le strade, come le posizioni: con l'assembler di prima
# assemblavano tutti senza errori, tranne space_troppo_obj -- l'assemblatore a
# oggetti l'overflow lo controllava gia', ed e' verde anche su HEAD.
set(_space "12 8 -1 -1 -2147483648")
vasm_check(space      MODE DUMPS EXPECT "${_space}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_space.vasm)
vasm_object(t_space SOURCE ${CMAKE_SOURCE_DIR}/tests/test_space.vasm)
vasm_program(test_space OBJECTS t_space)
vasm_check(space_obj  MODE DUMPS EXPECT "${_space}"
           PROGRAM test_space)
set(_err_space_nome     "space_nome[.]vasm:4: [.]space: 'NESSUNO' non e' un numero")
set(_err_space_negativo "space_negativo[.]vasm:8: [.]space: 'MENO' vale -2: il conteggio e' negativo")
set(_err_space_troppo   "space_troppo[.]vasm:7: data overflow")
set(_err_space_espressione "space_espressione[.]vasm:7: [.]space: 'N' e' seguito da '[*]'")
set(_err_res_extra      "res_extra[.]vasm:8: [.]res: 'T' e' seguito da '[*]'")
set(_err_word_sopra     "word_sopra[.]vasm:6: [.]word: 'GRANDE' vale 4294967301: non sta in 32 bit")
set(_err_word_sotto     "word_sotto[.]vasm:4: [.]word: '-2147483649' vale -2147483649: non sta in 32 bit")
# test_letterali — I LETTERALI OLTRE I 64 BIT CON SEGNO (22/10/2026, §3.97).
# strtoll senza errno saturava in silenzio: li 0xFFFFFFFFFFFFFFFF caricava
# 2^63-1. Ora -2^63..2^64-1, la regola di .word a 64 bit. Visto rosso con
# l'assembler di prima, sulle due strade. I casi d'errore qui sotto, ognuno un
# lettore: li, il negativo, il letterale in una .equ, l'offset di un simbolo,
# lo spiazzamento. Tutti assemblavano senza errori con l'assembler di prima.
set(_letterali "-1 -9223372036854775808 -9223372036854775808 -1 -1 9223372036854775807")
vasm_check(letterali     MODE DUMPS EXPECT "${_letterali}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_letterali.vasm)
vasm_object(t_letterali SOURCE ${CMAKE_SOURCE_DIR}/tests/test_letterali.vasm)
vasm_program(test_letterali OBJECTS t_letterali)
vasm_check(letterali_obj MODE DUMPS EXPECT "${_letterali}"
           PROGRAM test_letterali)
set(_err_64 "non sta in 64 bit")
set(_err_letterale_li       "letterale_li[.]vasm:5: '0x10000000000000000' ${_err_64}")
set(_err_letterale_negativo "letterale_negativo[.]vasm:5: '-9223372036854775809' ${_err_64}")
set(_err_letterale_equ      "letterale_equ[.]vasm:4: [.]equ X: '18446744073709551616' ${_err_64}")
set(_err_letterale_offset   "letterale_offset[.]vasm:7: '[+]0x10000000000000000' ${_err_64}")
set(_err_letterale_disp     "letterale_disp[.]vasm:5: '0x10000000000000000' ${_err_64}")
# Gli shift con l'immediato fuori da 0..63 (24/12/2026, §3.111): prima
# assemblavano tutti e due, su tutte e due le strade.
set(_err_shift_sopra "shift_sopra[.]vasm:9: 'slli' di 64: lo shift va da 0 a 63")
set(_err_shift_sotto "shift_sotto[.]vasm:7: 'srai' di -1: lo shift va da 0 a 63")
foreach(caso space_nome space_negativo space_troppo space_espressione
             res_extra word_sopra word_sotto
             letterale_li letterale_negativo letterale_equ letterale_offset
             letterale_disp shift_sopra shift_sotto)
  add_test(NAME errore_${caso}
           COMMAND vcpu_sim ${CMAKE_SOURCE_DIR}/tests/errori/${caso}.vasm)
  add_test(NAME errore_${caso}_obj
           COMMAND vcpu_sim asm ${CMAKE_SOURCE_DIR}/tests/errori/${caso}.vasm
                   -o ${CMAKE_BINARY_DIR}/errore_${caso}.vo)
  set_tests_properties(errore_${caso} errore_${caso}_obj PROPERTIES
                       PASS_REGULAR_EXPRESSION "${_err_${caso}}")
endforeach()
# test_include gira in modalita' legacy a file singolo (non ha oggetti ne'
# link), quindi i suoi -I se li scrive a mano invece di riceverli da
# INTERFACES. La lista cresce di uno a ogni libreria che si sposta, ed e' il
# vincolo che funziona: il file nomina tcb.vinc e pool.vinc, e pool.vinc tira
# dentro queue.vinc. Le cartelle si prendono dai target e non a percorso, cosi'
# seguono le librerie se si spostano ancora.
#
# Resta legacy di proposito: e' il test dell'assemblatore, e passargli i -I a
# mano e' proprio cio' che verifica. Le tre righe sono la sua asserzione.
# "20 16" dal 07/09/2026 (era "16 12"): il TCB ha guadagnato il campo pcb (§7.3),
# quindi TCB.size passa da 16 a 20 e TCB.state da +12 a +16. Il test non e'
# cambiato -- stampa gli offset che l'assembler produce -- e i due numeri nuovi
# sono la prova che li ha presi dalla dichiarazione e non da una copia.
# "24" dall'11/09/2026: il campo TCB.crit, che toglie la rotazione fra pari a
# chi tiene un mutex (tcb.vinc). TCB.state resta a +16: il campo e' in fondo.
# "28" dal 27/09/2026: il campo TCB.nopreempt, il SUPER TASK (§3.75). Anche lui
# in fondo, e TCB.state infatti non si muove.
vasm_check(include    MODE DUMPS EXPECT "28 16 16 512 1"
           IFLAGS -I$<TARGET_PROPERTY:vinc_tcb,INTERFACE_INCLUDE_DIRECTORIES>
                  -I$<TARGET_PROPERTY:vinc_pool,INTERFACE_INCLUDE_DIRECTORIES>
                  -I$<TARGET_PROPERTY:vinc_queue,INTERFACE_INCLUDE_DIRECTORIES>
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_include.vasm)
vasm_check(epsw       MODE DUMPS EXPECT "1 0 0 7"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_epsw.vasm)

# test_fctx — UN INTERRUPT NON DEVE CAMBIARE I NUMERI (28/09/2026).
#
# Lo stesso conto in float, 1/3*3 - 1, senza e con una trap in mezzo: i due
# risultati devono essere identici. Fino al 28/09 non lo erano (`0 2.98023e-08`):
# i registri f erano double e ctx_save li salva a 32 bit, quindi un task
# interrotto riprendeva coi suoi float arrotondati. Corretto nella macchina, con
# f a 32 bit come la memoria e i vettori; il ragionamento e' nel sorgente.
#
# Linkato a lib_hal e senza kernel: il soggetto e' il contesto dell'HAL.
vasm_object(t_fctx    SOURCE ${CMAKE_SOURCE_DIR}/tests/test_fctx.vasm)
vasm_program(test_fctx OBJECTS t_fctx LINK lib_hal)
vasm_check(fctx       MODE DUMPS PROGRAM test_fctx EXPECT "0 0")

# test_fdirty — OGNI TASK SALVA CIO' CHE HA TOCCATO (08/10/2026).
#
# I bit sporchi dell'estensione sono due, VDIRTY e FDIRTY, e i blocchi del
# frame anche. Quattro casi -- interi, float, vettori, tutti e due -- con l'ISR
# che misura la taglia del frame e sporca f1 e v0: 132, 196, 2192, 2256, e ogni
# registro ritrovato. Visto rosso con la macchina di prima (le float alzavano
# VDIRTY: "68 2128 0 2128 1 2128 0 1") e con l'HAL di prima (un blocco solo:
# "68 68 0 2192 1 2192 1 1"). Linkato a lib_hal e senza kernel, come test_fctx.
# Le taglie erano 68, 132, 2128, 2192 fino al 26/10 (§3.106): i registri
# scalari, epc e psw si salvano interi, 8 byte, e la parte fissa passa a 132.
# Dal 27/12/2026 (§3.123, il ramo scalare) i casi sono due, interi e float:
# l'HAL non salva piu' il blocco dei vettori, e la CPU non li ha.
vasm_object(t_fdirty    SOURCE ${CMAKE_SOURCE_DIR}/tests/test_fdirty.vasm)
vasm_program(test_fdirty OBJECTS t_fdirty LINK lib_hal)
vasm_check(fdirty       MODE DUMPS PROGRAM test_fdirty EXPECT "132 196 1")

# test_vcvt — LA PRIMA CONVERSIONE INTERO -> FLOAT (28/09/2026).
#
# I campioni dell'ADC sono interi a 12 bit, la FFT e' in float, e fino a oggi
# l'ISA non convertiva. Il test e' l'uso vero: I e Q alternati, un vload a
# passo 8 per canale, vcvt, e somme ed estremi fatti a mano nel sorgente. Senza
# vcvt escono NaN e denormali.
vasm_check(vcvt       MODE DUMPS EXPECT "2247 2047 -2050 -2048" ARGS --vettoriale
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vcvt.vasm)

# test_adc — L'ADC A 12 BIT, I e Q, A BLOCCHI (28/09/2026).
#
# Lo stesso programma con TRE segnali, e cambiano solo gli ultimi due numeri:
#   adc_pos   +250 kHz, A = 1000   il fasore gira di +90 gradi a campione: +1
#   adc_neg   -250 kHz, A = 1000   gira al contrario: -1. Prova che I e Q non
#                                  sono scambiati -- visto rosso scambiandoli
#   adc_sat   0 Hz,     A = 3000   fuori scala: I0 SATURA a 2047, e il modulo in
#                                  milioni vale 4 invece di 9 -- visto rosso
#                                  togliendo la saturazione
# I primi otto sono la periferica: stato, overrun ignorato e abbassato dalla
# lettura, il blocco che si RIEMPIE nel tempo, il contatore, la DMA che si
# ferma a ADC_COUNT. La fase del segnale non si asserisce: dipende dal ciclo di
# avvio, e il perche' e' nel sorgente.
#
# A file singolo come test_cmp: il soggetto e' la MACCHINA.
vasm_check(adc_pos    MODE DUMPS EXPECT "0 1 3 1 1 4 0 0 1 1"
           ARGS --adc 250000,1000
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_adc.vasm)
vasm_check(adc_neg    MODE DUMPS EXPECT "0 1 3 1 1 4 0 0 -1 1"
           ARGS --adc -250000,1000
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_adc.vasm)
vasm_check(adc_sat    MODE DUMPS EXPECT "0 1 3 1 1 4 0 0 0 4"
           ARGS --adc 0,3000
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_adc.vasm)

# test_tx — IL TRASMETTITORE E L'ACCECAMENTO (07/10/2026, §3.83).
#
# Un campione preso col TX acceso o entro la commutazione T/R (10 us) esce
# saturato, e alza TX_BLIND. Tre blocchi: A subito dopo il TX, tutto accecato
# (4); B a commutazione finita, pulito (0); C a cavallo della fine, 11
# accecati in testa e poi puliti. Visto rosso togliendo l'accecamento (A
# pulito) e togliendo la sola commutazione (A e C danno 1). Senza --adc:
# pulito vuol dire (0, 0), accecato (2047, 2047).
vasm_check(tx         MODE DUMPS EXPECT "0 200 1 5 1 4 2 0 0 0 11 11"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_tx.vasm)

# test_eco — L'ECO DAL MONDO ESTERNO (07/10/2026, §3.84).
#
# Il mondo e' un processo a parte, tools/mare.py, in lockstep col simulatore.
# Un TX, una finestra, l'acqua ferma a 90 km senza rumore: il fronte cade a
# tau = 2 * 90000 / c = 60.041,5 tick dal TX, quindi il primo campione oltre
# meta' ampiezza e' a 60042 -- il conto e' fatto a mano, non dal mondo. Poi il
# segno di I (il TX parte con TX_NEG) e TX_STATUS, pulito. Visto rosso col
# ritardo contato da zero invece che dal TX.
vasm_check(eco        MODE DUMPS EXPECT "60042 -1 0"
           ARGS --eco-cmd "python3 ${CMAKE_SOURCE_DIR}/tools/mare.py ${CMAKE_SOURCE_DIR}/tests/eco_piatto.scena"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_eco.vasm)

# test_adc_at — L'AVVIO DELL'ADC A UN ISTANTE PROGRAMMATO (08/10/2026, §3.86).
#
# ADC_AT al posto dell'anticipo in software dello slot RX. Tre giri, tre fasi
# del programma -- armato subito, all'ultimo con l'ADC riprogrammato dopo,
# riarmato con l'istante dentro una div -- e lo stesso fronte di test_eco,
# 60042. Poi il ritardo (2, abbassato dalla lettura: 0; nessun blocco in piu':
# 3) e l'istante dentro un blocco di ADC_CTRL (overrun 2, blocchi 4, disarmato
# 0). Visto rosso con l'ADC che parte all'armamento; e con quattro mutanti,
# ognuno rosso nel suo giro: configurazione congelata all'avvio, secondo
# armamento ignorato, avvio al confine invece che all'istante, niente ritardo
# o niente overrun.
vasm_check(adc_at     MODE DUMPS EXPECT "1 0 60042 60042 60042 2 0 3 2 4 0"
           ARGS --eco-cmd "python3 ${CMAKE_SOURCE_DIR}/tools/mare.py ${CMAKE_SOURCE_DIR}/tests/eco_piatto.scena"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_adc_at.vasm)

# test_tx_at — IL TX A UN ISTANTE PROGRAMMATO (25/10/2026).
#
# TX_AT al posto della sw su TX_CTRL all'istante del TX: la latenza della
# sveglia di chi lo arma non entra piu' nel tempo del TX. Tre giri, tre fasi
# del programma -- armato in anticipo col segno negativo registrato da TX_CTRL
# senza TX_START, all'ultimo con segno e durata cambiati dopo, riarmato con
# l'istante dentro una div -- e lo stesso fronte, 60042 dal TX. Poi il ritardo
# (2, abbassato: 0; nessun TX: 0) e l'istante dentro un TX acceso (TX_ON |
# TX_OVERRUN, 5; disarmato, 0). I sei mutanti, con le uscite previste, in
# fondo al sorgente.
vasm_check(tx_at      MODE DUMPS EXPECT "1 0 60042 -1 1 60042 -1 60042 1 2 0 0 5 0"
           ARGS --eco-cmd "python3 ${CMAKE_SOURCE_DIR}/tools/mare.py ${CMAKE_SOURCE_DIR}/tests/eco_piatto.scena"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_tx_at.vasm)

# test_adc_pp — IL BUFFER PING-PONG DELL'ADC (25/10/2026).
#
# ADC_ADDR = ADC_BUF: la DMA scrive nel banco nascosto e i banchi si scambiano
# a blocco finito. Senza segnale, i blocchi si riconoscono dal TX: A accecato
# (2047), B pulito (0), C accecato. Chi legge vede sempre l'ultimo blocco
# intero -- anche a meta' del blocco dopo --, coi vettori come con lw, e una sw
# nella finestra non la cambia. Tre mutanti, nel sorgente.
vasm_check(adc_pp     MODE DUMPS EXPECT "0 2047 2047 2047 2047 2047 0 0 0 2047 2047 2047"
           ARGS --vettoriale
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_adc_pp.vasm)

# test_amp — DUE CPU (29/09/2026, §3.79). Due programmi, uno per CPU, sulla
# stessa scheda: `run test_amp0.vx test_amp1.vx`. Il soggetto e' la MACCHINA
# -- la RAM condivisa, lo spinlock hardware, la mailbox -- e niente kernel.
#   cpu0:768   la raffica di 5 parole a una FIFO di 4: PEER_FULL | OVERRUN
#   cpu1:10    la CPU 1 riceve, a interrupt, 1+2+3+4
#   cpu1:4     ...quattro parole: la quinta e' persa
#   cpu0:200   il contatore in RAM condivisa, 100 incrementi per CPU sotto
#              lo spinlock: nessuno perso
# L'ordine e' quello del tempo simulato, ed e' deterministico. Visto rosso
# togliendo lo spinlock (il contatore perde incrementi) e l'overrun (256).
#
# E dal 29/09 (la tappa 3) le due parole in RAM condivisa sono DICHIARATE:
# t_amp_shared non ha codice, dichiara `contatore` e `pronto` in .shared, ed e'
# linkato in TUTTE E DUE le immagini -- una sorgente di verita' invece di
# SHARED_BASE + 0 e + 4 scritti a mano nei due sorgenti. L'indirizzo lo decide
# la regione SHARED del file di collocazione, e `run` verifica che le due
# immagini siano d'accordo prima di far partire le CPU.
vasm_object(t_amp0     SOURCE ${CMAKE_SOURCE_DIR}/tests/test_amp0.vasm
                       INTERFACES vinc_hal)
vasm_object(t_amp1     SOURCE ${CMAKE_SOURCE_DIR}/tests/test_amp1.vasm
                       INTERFACES vinc_hal)
vasm_object(t_amp_shared SOURCE ${CMAKE_SOURCE_DIR}/tests/test_amp_shared.vasm)
vasm_program(test_amp0 OBJECTS t_amp0 t_amp_shared)
vasm_program(test_amp1 OBJECTS t_amp1 t_amp_shared)
get_target_property(_amp1_vx test_amp1 VASM_OUTPUT)
vasm_check(amp        MODE DUMPS PROGRAM test_amp0 ARGS ${_amp1_vx}
           EXPECT "cpu0:768 cpu1:10 cpu1:4 cpu0:200")

# E il controllo dell'accordo, VISTO ROSSO: test_amp1 linkato con una .shared in
# cui `contatore` e' di due parole invece di una. Tutto assembla e tutto linka --
# i nomi e l'ordine sono gli stessi -- ma `pronto` finisce quattro byte piu'
# avanti, e la CPU 0 aspetterebbe per sempre un flag a un indirizzo dove nessuno
# scrive. `run` lo dice prima di far partire le CPU, ed e' per questo che nel
# .vx c'e' la DIMENSIONE e non solo l'indirizzo: qui la prima cosa che non
# combacia e' la dimensione di `contatore`.
vasm_object(t_amp_shared_larga SOURCE ${CMAKE_SOURCE_DIR}/tests/test_amp_shared_larga.vasm)
vasm_program(test_amp1_larga   OBJECTS t_amp1 t_amp_shared_larga)
get_target_property(_amp1l_vx test_amp1_larga VASM_OUTPUT)
get_target_property(_amp0_vx  test_amp0 VASM_OUTPUT)
add_test(NAME locator_disaccordo COMMAND vcpu_sim run ${_amp0_vx} ${_amp1l_vx})
set_tests_properties(locator_disaccordo PROPERTIES
                     PASS_REGULAR_EXPRESSION "variabile condivisa 'contatore' e' a 2097152 \\(4 byte\\).*e a 2097152 \\(8 byte\\)")

# test_guasto — UN ACCESSO FUORI MEMORIA FERMA LA MACCHINA (26/10/2026, §3.104).
# Prima si stampava e si proseguiva, e il 25/10 un ciclo che stampava senza
# fine ha mandato il VPS in OOM (§3.103). Tre test sullo stesso sorgente:
#   guasto       il messaggio, una volta sola (la prima corsia del vload) e
#                con l'istruzione; niente dopo
#   guasto_rc    il codice d'uscita non e' zero (e' 3)
#   guasto_amp   si ferma TUTTA la scheda: la CPU 1 e' test_amp1, che aspetta
#                per sempre quattro parole in mailbox che non arrivano
# Visti rossi col simulatore di prima: quattro messaggi e "r1 = 2", codice 0,
# e guasto_amp appeso fino al TIMEOUT.
add_test(NAME guasto    COMMAND vcpu_sim --vettoriale ${CMAKE_SOURCE_DIR}/tests/test_guasto.vasm)
add_test(NAME guasto_rc COMMAND vcpu_sim --vettoriale ${CMAKE_SOURCE_DIR}/tests/test_guasto.vasm)
set_tests_properties(guasto PROPERTIES
  PASS_REGULAR_EXPRESSION "float load out of bounds at 0x400000, istruzione 5: la macchina si ferma"
  FAIL_REGULAR_EXPRESSION "r1 = 2;0x400004")
set_tests_properties(guasto_rc PROPERTIES WILL_FAIL TRUE)
vasm_object(t_guasto SOURCE ${CMAKE_SOURCE_DIR}/tests/test_guasto.vasm)
vasm_program(test_guasto OBJECTS t_guasto t_amp_shared)
get_target_property(_guasto_vx test_guasto VASM_OUTPUT)
get_target_property(_amp1g_vx  test_amp1   VASM_OUTPUT)
add_test(NAME guasto_amp COMMAND vcpu_sim run ${_guasto_vx} ${_amp1g_vx} --vettoriale)
set_tests_properties(guasto_amp PROPERTIES
  PASS_REGULAR_EXPRESSION "\\[cpu0\\] runtime error: float load out of bounds at 0x400000")

# test_indirizzi — GLI INDIRIZZI MODULO 2^64 (24/12/2026, §3.112). Vicino a
# INT64_MAX l'indirizzo, o il controllo dei limiti, traboccava: un bus fault
# deve dirlo la macchina. Visti rossi col simulatore di prima: BORDO e LD in
# SEGMENTATION FAULT (rc 139: adc_buf_ptr, addr + len diventava negativo e
# passava il controllo); gli altri due solo con -fsanitize=undefined.
foreach(v NESSUNA BORDO LD PASSO)
  add_test(NAME indirizzi_${v}
           COMMAND vcpu_sim --vettoriale -D ${v} ${CMAKE_SOURCE_DIR}/tests/test_indirizzi.vasm)
  set_tests_properties(indirizzi_${v} PROPERTIES FAIL_REGULAR_EXPRESSION "r1 = 2")
endforeach()
set_tests_properties(indirizzi_NESSUNA PROPERTIES PASS_REGULAR_EXPRESSION
  "word load out of bounds at 0x8000000000000000, istruzione 3: la macchina si ferma")
set_tests_properties(indirizzi_BORDO PROPERTIES PASS_REGULAR_EXPRESSION
  "word load out of bounds at 0x7ffffffffffffffe, istruzione 3: la macchina si ferma")
set_tests_properties(indirizzi_LD PROPERTIES PASS_REGULAR_EXPRESSION
  "doubleword load out of bounds at 0x7ffffffffffffffc, istruzione 3: la macchina si ferma")
set_tests_properties(indirizzi_PASSO PROPERTIES PASS_REGULAR_EXPRESSION
  "float load out of bounds at 0x4000000000000000, istruzione 5: la macchina si ferma")

# test_divzero — LA DIVISIONE PER ZERO FERMA LA MACCHINA (24/12/2026, §3.111).
# Decisione dell'utente: il quoziente non esiste, la macchina si ferma come
# per il bus fault, col codice d'uscita 4 (il bus fault e' 3). Prima div e rem
# davano 0 in silenzio. Il codice d'uscita si guarda ESATTO: WILL_FAIL direbbe
# solo "non zero", e un 3 o un 136 passerebbero per buoni.
# Visti rossi col simulatore di prima: nessun messaggio, "r1 = 2", codice 0.
add_test(NAME divzero     COMMAND vcpu_sim ${CMAKE_SOURCE_DIR}/tests/test_divzero.vasm)
add_test(NAME divzero_rem COMMAND vcpu_sim -D REM ${CMAKE_SOURCE_DIR}/tests/test_divzero.vasm)
add_test(NAME divzero_rc  COMMAND sh -c "\"$0\" \"$1\"; echo rc=$?"
                                  $<TARGET_FILE:vcpu_sim>
                                  ${CMAKE_SOURCE_DIR}/tests/test_divzero.vasm)
set_tests_properties(divzero PROPERTIES
  PASS_REGULAR_EXPRESSION "div per zero, istruzione 3: la macchina si ferma"
  FAIL_REGULAR_EXPRESSION "r1 = 2")
set_tests_properties(divzero_rem PROPERTIES
  PASS_REGULAR_EXPRESSION "rem per zero, istruzione 3: la macchina si ferma"
  FAIL_REGULAR_EXPRESSION "r1 = 2")
set_tests_properties(divzero_rc PROPERTIES PASS_REGULAR_EXPRESSION "rc=4\n")
# divu e remu (24/12/2026, §3.115): la stessa regola. Visti rossi ("unknown
# mnemonic 'divu'"), e col mutante che sul divisore zero da' 0 senza fermarsi.
foreach(v DIVU REMU)
  string(TOLOWER ${v} _mn)
  add_test(NAME divzero_${_mn}
           COMMAND sh -c "\"$0\" -D $1 \"$2\"; echo rc=$?"
                   $<TARGET_FILE:vcpu_sim> ${v}
                   ${CMAKE_SOURCE_DIR}/tests/test_divzero.vasm)
  set_tests_properties(divzero_${_mn} PROPERTIES
    PASS_REGULAR_EXPRESSION "${_mn} per zero, istruzione 3: la macchina si ferma.*rc=4\n"
    FAIL_REGULAR_EXPRESSION "r1 = 2")
endforeach()

# test_fdivzero — FDIV PER ZERO DA' IL RISULTATO IEEE (27/12/2026, §3.118,
# il punto 15). Per gli float il risultato esiste (+inf, -inf, NaN), quindi la
# macchina lo da' e prosegue, codice d'uscita 0. Il segno del NaN e' dell'host
# (x86 stampa "-nan"). Visto rosso col simulatore di prima: quattro "= 0".
# Mutanti: lo zero senza segno (1/-0 = +inf), il segno del dividendo ignorato
# (-1/0 = +inf), 0/0 = 0.
add_test(NAME fdivzero COMMAND sh -c "\"$0\" \"$1\"; echo rc=$?"
                               $<TARGET_FILE:vcpu_sim>
                               ${CMAKE_SOURCE_DIR}/tests/test_fdivzero.vasm)
set_tests_properties(fdivzero PROPERTIES
  PASS_REGULAR_EXPRESSION "f2 = inf\nf4 = -inf\nf5 = -?nan\nf7 = -inf\nr1 = 2\n.*rc=0\n")

# test_senza_vettori — UNA CPU SENZA UNITA' VETTORIALE (27/12/2026, §3.123,
# il ramo scalare). Senza --vettoriale un'istruzione vettoriale ferma la
# macchina col codice d'uscita 5; con --vettoriale gira. Tre specie: setvl
# (alza VDIRTY), mfvl (legge), vstore (va in memoria). Visto rosso col
# simulatore di prima: "r1 = 2" e codice 0, e "opzione sconosciuta". Mutanti:
# le vettoriali riconosciute dal bit sporco (passano mfvl e vstore), il
# controllo dopo l'avanzamento di pc ("istruzione 4"), l'opzione ignorata.
foreach(v "" LEGGE SCRIVE)
  if(v STREQUAL "")
    set(_def "")
    set(_nome senza_vettori)
  else()
    set(_def "-D ${v}")      # una stringa: $1 non quotato la divide in due
    string(TOLOWER ${v} _min)
    set(_nome senza_vettori_${_min})
  endif()
  add_test(NAME ${_nome}
           COMMAND sh -c "\"$0\" $1 \"$2\"; echo rc=$?"
                   $<TARGET_FILE:vcpu_sim> "${_def}"
                   ${CMAKE_SOURCE_DIR}/tests/test_senza_vettori.vasm)
  set_tests_properties(${_nome} PROPERTIES
    PASS_REGULAR_EXPRESSION "istruzione vettoriale '[^']*' senza unita' vettoriale, istruzione 3: la macchina si ferma.*rc=5\n"
    FAIL_REGULAR_EXPRESSION "r1 = 2")
  add_test(NAME ${_nome}_con
           COMMAND sh -c "\"$0\" --vettoriale $1 \"$2\"; echo rc=$?"
                   $<TARGET_FILE:vcpu_sim> "${_def}"
                   ${CMAKE_SOURCE_DIR}/tests/test_senza_vettori.vasm)
  set_tests_properties(${_nome}_con PROPERTIES
    PASS_REGULAR_EXPRESSION "r1 = 1\nr1 = 2\n.*rc=0\n")
endforeach()

# test_ld_sd — GLI ACCESSI A 64 BIT (26/10/2026, §3.106). I registri scalari
# sono a 64 bit e lw/sw ne portano 32: il contesto e .proc salvavano con sw, e
# un valore oltre i 32 bit tornava troncato. Otto numeri calcolati con Python
# nel sorgente; due volte, come test_costanti. Visto rosso con l'assembler di
# prima: "unknown mnemonic 'sd'". E ld nell'MMIO, dove i registri sono a 32
# bit: ferma la macchina come un bus fault.
set(_ld_sd "1311768467463790320 -1698898192 305419896 2459565876208275729 1311768467463790320 -2 -2 -1")
vasm_check(ld_sd     MODE DUMPS EXPECT "${_ld_sd}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_ld_sd.vasm)
vasm_object(t_ld_sd SOURCE ${CMAKE_SOURCE_DIR}/tests/test_ld_sd.vasm)
vasm_program(test_ld_sd OBJECTS t_ld_sd)
vasm_check(ld_sd_obj MODE DUMPS EXPECT "${_ld_sd}"
           PROGRAM test_ld_sd)
# test_byte — GLI ACCESSI A BYTE (24/12/2026, §3.112). La forma approvata
# dall'utente: lb lbu lh lhu lwu sb sh, little endian, senza allineamento, al
# costo di lw. I numeri, da Python, sono spiegati nel sorgente; due volte, come
# test_ld_sd. Visto rosso con l'assembler di prima ("unknown mnemonic 'lb'") e
# coi due mutanti di §3.109: lbu che estende il segno, sb che scrive 4 byte.
set(_byte "-128 128 -1 255 -128 65408 511 -32767 32769 -2147352704 2147614592 2147516417 127 32767 286340113 2459565876509146658 77")
vasm_check(byte     MODE DUMPS EXPECT "${_byte}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_byte.vasm)
vasm_object(t_byte SOURCE ${CMAKE_SOURCE_DIR}/tests/test_byte.vasm)
vasm_program(test_byte OBJECTS t_byte)
vasm_check(byte_obj MODE DUMPS EXPECT "${_byte}"
           PROGRAM test_byte)
# Nell'MMIO lb, lh, sb e sh fermano la macchina (i registri sono a 32 bit),
# lwu no. Una variante per istruzione. Il messaggio con l'istruzione 6 prova
# anche che lwu (la 3) e' passata: il primo guasto vince, e si dice una volta.
foreach(v LB LH SB SH)
  string(TOLOWER ${v} _mn)
  if(_mn MATCHES "^l")
    set(_cosa "load")
  else()
    set(_cosa "store")
  endif()
  if(_mn MATCHES "b$")
    set(_cosa "byte ${_cosa}")
  else()
    set(_cosa "halfword ${_cosa}")
  endif()
  add_test(NAME byte_mmio_${_mn}
           COMMAND vcpu_sim -D ${v} -I ${CMAKE_SOURCE_DIR}/hal/interface
                   ${CMAKE_SOURCE_DIR}/tests/test_byte_mmio.vasm)
  set_tests_properties(byte_mmio_${_mn} PROPERTIES
    PASS_REGULAR_EXPRESSION "${_cosa} nell'MMIO a 0x100030, istruzione 6"
    FAIL_REGULAR_EXPRESSION "r1 = 3;istruzione 3")
endforeach()
# sb e sh dentro `current`: il canale MARK_EXEC guarda la parola ricomposta.
# Quattro marche, nella registrazione (ciclo canale valore current ...).
add_test(NAME byte_current
         COMMAND sh -c "\"$0\" --marks \"$1\" \"$2\" && cat \"$1\""
                 $<TARGET_FILE:vcpu_sim> ${CMAKE_BINARY_DIR}/byte_current.txt
                 ${CMAKE_SOURCE_DIR}/tests/test_byte_current.vasm)
set_tests_properties(byte_current PROPERTIES PASS_REGULAR_EXPRESSION
  "marche: 4 in .*\n[0-9]+ 0 9 9 0 0 0\n[0-9]+ 0 265 265 0 0 0\n[0-9]+ 0 16777481 16777481 0 0 0\n[0-9]+ 0 16777479 16777479 0 0 0\n")

# test_confronti — SALTI E CONFRONTI (24/12/2026, §3.114). I punti 6 e 7 di
# §3.112, approvati dall'utente: bge bltu bgeu veri, bgt ble bgtu bleu pseudo
# (gli operandi scambiati), slt e sltu. I numeri sono spiegati nel sorgente; due
# volte, perche' i salti nuovi sono rilocabili. Visto rosso con l'assembler di
# prima ("unknown mnemonic 'bge'") e coi mutanti: bge come blt scambiata, bltu
# e sltu col segno, slt fuori dalla lista di .proc.
set(_confronti "1 0 1 1 0 1 1 0 0 1 1 0 1 0 1 0 0 1 0 1 1 0 77")
vasm_check(confronti     MODE DUMPS EXPECT "${_confronti}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_confronti.vasm)
vasm_object(t_confronti SOURCE ${CMAKE_SOURCE_DIR}/tests/test_confronti.vasm)
vasm_program(test_confronti OBJECTS t_confronti)
vasm_check(confronti_obj MODE DUMPS EXPECT "${_confronti}"
           PROGRAM test_confronti)

# test_divu — LA DIVISIONE SENZA SEGNO (24/12/2026, §3.115). Il punto 9 di
# §3.112: divu e remu, come RV64; il divisore zero ferma la macchina come per
# div (test_divzero, le varianti DIVU e REMU). I numeri sono spiegati nel
# sorgente; due volte. Visto rosso ("unknown mnemonic 'divu'") e coi mutanti:
# divu e remu col segno, divu fuori dalla lista di .proc.
set(_divu "9223372036854775807 1 9223372036854775804 1 0 -9223372036854775808 3 1 0 100 1 0 6148914691236517205 0 77")
vasm_check(divu     MODE DUMPS EXPECT "${_divu}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_divu.vasm)
vasm_object(t_divu SOURCE ${CMAKE_SOURCE_DIR}/tests/test_divu.vasm)
vasm_program(test_divu OBJECTS t_divu)
vasm_check(divu_obj MODE DUMPS EXPECT "${_divu}"
           PROGRAM test_divu)

# test_shift_reg — GLI SHIFT PER REGISTRO (24/12/2026, §3.116). Il punto 10 di
# §3.112: sll srl sra, coi 6 bit bassi del registro come RV64 (64 fa 0, -1 fa
# 63). I numeri sono spiegati nel sorgente; due volte. Visto rosso ("unknown
# mnemonic 'sll'") e coi mutanti: sra come srl, srl come sra, lo shift di 64 o
# piu' che satura a 0, sra fuori dalla lista di .proc.
set(_shift_reg "-9223372036854775808 1 -9223372036854775808 15 -1 1 -1 -9 16 -9223372036854775808 -1 77")
vasm_check(shift_reg     MODE DUMPS EXPECT "${_shift_reg}"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_shift_reg.vasm)
vasm_object(t_shift_reg SOURCE ${CMAKE_SOURCE_DIR}/tests/test_shift_reg.vasm)
vasm_program(test_shift_reg OBJECTS t_shift_reg)
vasm_check(shift_reg_obj MODE DUMPS EXPECT "${_shift_reg}"
           PROGRAM test_shift_reg)

# test_proc64 — .proc RESTITUISCE I REGISTRI INTERI (26/10/2026, §3.106): il
# prologo salva con sd. Visto rosso col .proc di prima, che salvava con sw:
# "-1698898192 -705032704", le parole basse col loro segno.
vasm_check(proc64     MODE DUMPS EXPECT "1311768467463790320 -5000000000"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_proc64.vasm)
vasm_object(t_proc64 SOURCE ${CMAKE_SOURCE_DIR}/tests/test_proc64.vasm)
vasm_program(test_proc64 OBJECTS t_proc64)
vasm_check(proc64_obj MODE DUMPS EXPECT "1311768467463790320 -5000000000"
           PROGRAM test_proc64)

# vc_aritmetica — IL PRIMO PROGRAMMA VC (27/12/2026, §3.126). Il primo passo
# di vc (docs/proposta-vc.md): tests/vc/aritmetica.c compilato da vc, linkato
# col chiamante in assembly. I numeri sono spiegati nel chiamante. Visto rosso
# senza vc, e coi mutanti: niente zext32, gli argomenti scambiati, il ritorno
# in r2, la costante ignorata.
vc_object(t_vc_aritmetica SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/aritmetica.c)
vasm_object(t_vc_aritmetica_main
            SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_aritmetica.vasm)
vasm_program(test_vc_aritmetica OBJECTS t_vc_aritmetica_main t_vc_aritmetica)
vasm_check(vc_aritmetica MODE DUMPS EXPECT "6 0 5 4294967293"
           PROGRAM test_vc_aritmetica)

# vc_controllo — IL CORPO DI UNA FUNZIONE (27/12/2026, §3.127). Il secondo
# passo di vc: le locali, l'assegnamento, if/else, while, il return
# anticipato, i confronti, && || ! e boolean. I numeri sono spiegati nel
# chiamante. Visto rosso con vc di prima ("controllo.c:11: 'uint32': non
# ancora in vc", la prima locale), e coi mutanti: if ed else scambiati, <=
# come <, && come ||, il return anticipato che non esce, il salto del while
# all'etichetta sbagliata.
vc_object(t_vc_controllo SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/controllo.c)
vasm_object(t_vc_controllo_main
            SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_controllo.vasm)
vasm_program(test_vc_controllo OBJECTS t_vc_controllo_main t_vc_controllo)
vasm_check(vc_controllo MODE DUMPS EXPECT "21 7 1 0 1 4 10"
           PROGRAM test_vc_controllo)
# vc_segno — SINT32 (27/12/2026, §3.128). Il terzo passo di vc: le costanti
# con segno, il meno, (uint32) e (sint32), i confronti con segno. I numeri, e
# quelli dei mutanti calcolati prima del codice, sono nel chiamante.
vc_object(t_vc_segno SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/segno.c)
vasm_object(t_vc_segno_main
            SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_segno.vasm)
vasm_program(test_vc_segno OBJECTS t_vc_segno_main t_vc_segno)
vasm_check(vc_segno MODE DUMPS
           EXPECT "-1 2147483647 1 0 3 -5 -2147483648 4294967295 -1"
           PROGRAM test_vc_segno)
# vc_esterne — LE CHIAMATE VERSO L'ASSEMBLY (27/12/2026, §3.130). Il quinto
# passo di vc visto da chi chiama: due funzioni in assembly che sporcano
# r1..r9, r10..r13 e r14 che devono tornare com'erano. L'oracolo non vede
# l'assembly: i numeri, e quelli dei mutanti scritti prima del codice, sono
# nel chiamante. Le chiamate fra funzioni VC le controlla oracolo_chiamate.
vc_object(t_vc_esterne SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/esterne.c)
vasm_object(t_vc_esterne_main
            SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_esterne.vasm)
vasm_program(test_vc_esterne OBJECTS t_vc_esterne_main t_vc_esterne)
vasm_check(vc_esterne MODE DUMPS EXPECT "7 9 8 16 1010 1111 1212 1313 0"
           PROGRAM test_vc_esterne)
# vc_disposizione — LE STRUTTURE VISTE DALL'ASSEMBLY (28/12/2026, §3.131). Il
# sesto passo di vc: un chiamante che include i VERI tcb.vinc e
# semaphore.vinc legge e scrive i campi che le funzioni VC leggono e
# scrivono. L'oracolo non vede gli offset (gcc e vc sarebbero d'accordo
# anche sbagliando): li vede questo test. I numeri, e i mutanti, sono nel
# chiamante e in §3.131.
vc_object(t_vc_disposizione SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/disposizione.c)
vasm_object(t_vc_disposizione_main
            SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_disposizione.vasm
            INTERFACES vinc_tcb vinc_semaphore)
vasm_program(test_vc_disposizione OBJECTS t_vc_disposizione_main t_vc_disposizione)
vasm_check(vc_disposizione MODE DUMPS EXPECT "3 0 5 0 0 2 1 -1 -2 77 1 2 8 48 9 0 1"
           PROGRAM test_vc_disposizione)
# vc --check si ferma dopo i tipi: niente da dire, niente scritto.
add_test(NAME vc_check
         COMMAND sh -c "\"$0\" --check \"$1\"; echo rc=$?"
                 $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/controllo.c)
set_tests_properties(vc_check PROPERTIES PASS_REGULAR_EXPRESSION "^rc=0\n$")

# vc_forma_ir — LA FORMA DELL'IR (29/12/2026, §3.138). Il primo commit del
# passo 7b: l'IR esatto (docs/proposta-vc.md, sezione 8). vc --emit-ir su
# tests/vc/forma_ir.c deve dare tests/vc/forma_ir.ir, scritto a mano: le 16
# istruzioni, i tipi in testa alla funzione, e i tipi esatti dei temporanei
# nel commento (sub di due u32 e' s33, mul u64). Si lancia dalla radice del
# repo, perche' la prima riga dell'IR nomina il sorgente com'e' scritto.
add_test(NAME vc_forma_ir
         COMMAND sh -c "\"$0\" tests/vc/forma_ir.c -o /dev/null --emit-ir \"$1\" && diff -u tests/vc/forma_ir.ir \"$1\""
                 $<TARGET_FILE:vc> ${CMAKE_BINARY_DIR}/forma_ir.ir
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# vc_traccia — LA TRACCIA LEGGIBILE (01/01/2027, §3.141). Il 3b, primo
# commit: vc --esegui-ir --traccia - scrive sullo schermo ogni istruzione
# eseguita, coi valori in decimale e i bit in esadecimale nella larghezza
# del tipo, i salti fatti o no, le etichette, le chiamate rientrate col
# valore restituito e il risultato di ogni caso. Confrontata con
# tests/vc/traccia.txt, scritta a mano. Dalla radice, come vc_forma_ir.
add_test(NAME vc_traccia
         COMMAND sh -c "\"$0\" tests/vc/forma_ir.c --esegui-ir tests/vc/traccia.casi --traccia - > \"$1\" && diff -u tests/vc/traccia.txt \"$1\""
                 $<TARGET_FILE:vc> ${CMAKE_BINARY_DIR}/traccia.txt
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# vc_giro_* — IL LETTORE DELL'IR (01/01/2027, §3.140). Il 7b, terzo commit
# (3a): vc legge un file .ir. Su ogni sorgente di tests/vc che compila, l'IR
# scritto da vc, riletto, deve dare lo stesso IR e lo stesso .vasm
# (cmake/vc_giro.cmake). forma_ir.c ha tutte le istruzioni, le globali e
# un'esterna; disposizione.c le globali extern.
foreach(src aritmetica array chiamate controllo disposizione esterne forma_ir
            segno strutture locali statiche blocchi esegui/esterna esegui/fuori
            esegui/tetto)
  string(REPLACE "/" "_" nome "${src}")
  add_test(NAME vc_giro_${nome}
           COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/vc_giro.cmake
                   -- $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/${src}.c
                   ${CMAKE_BINARY_DIR}/vc_giro/${nome})
endforeach()

# vc_ir_errore_* — IL VERIFICATORE E IL LETTORE SU UN IR SCRITTO A MANO
# (01/01/2027, §3.140). Cio' che l'abbassamento non produce mai, e quindi
# nessun .c poteva provare: un temporaneo vivo attraverso una call (il
# mutante N5 di §3.139, verde fino a oggi), un tipo scritto sbagliato (N4),
# un wrap mancante, un confronto fra due costanti. Poi gli errori del testo.
# Dal §3.142 le regole della regione del forall. Con --check: il lettore e il
# primo verificatore, sulla forma col forall che esegue l'interprete. Con -o
# il verificatore dopo il passo forall -> ciclo fermerebbe da solo un
# temporaneo che passa il bordo (il mutante F4 di §3.142).
set(_vc_ir_v "verificatore: in f, ")
set(_vc_ir_letto "letto senza essere scritto su ogni cammino [(]o vivo attraverso una call, un salto all'indietro o il bordo di un forall[)]")
set(_vc_ir_err_temp_call "temp_call[.]ir:11: ${_vc_ir_v}'t3: u32 = wrap[.]u32 t1': t1 ${_vc_ir_letto}")
set(_vc_ir_err_temp_cammino "temp_cammino[.]ir:8: ${_vc_ir_v}'t2: u32 = wrap[.]u32 t1': t1 ${_vc_ir_letto}")
set(_vc_ir_err_temp_indietro "temp_indietro[.]ir:9: ${_vc_ir_v}'t2: u32 = wrap[.]u32 t1': t1 ${_vc_ir_letto}")
set(_vc_ir_err_tipo_scritto "tipo_scritto[.]ir:5: ${_vc_ir_v}'t1: u33 = sub x, y': il risultato e' scritto u33, le regole danno s33")
set(_vc_ir_err_senza_wrap "senza_wrap[.]ir:7: ${_vc_ir_v}'d = t1': il valore e' s33, ci vuole u32")
set(_vc_ir_err_confronto_misto "confronto_misto[.]ir:5: ${_vc_ir_v}'if x < y goto L1': il secondo operando e' s32, ci vuole u32")
set(_vc_ir_err_costante_fuori "costante_fuori[.]ir:7: ${_vc_ir_v}'store[.]u32 \\[t1\\], 4294967296': il valore scritto: la costante 4294967296 non sta in u32")
set(_vc_ir_err_ptr_costante "ptr_costante[.]ir:5: ${_vc_ir_v}'ret 5': il valore restituito: la costante 5 non sta in ptr")
set(_vc_ir_err_etichetta_mancante "etichetta_mancante[.]ir:5: ${_vc_ir_v}'goto L7': il salto non ha la sua etichetta in questa funzione")
set(_vc_ir_err_etichetta_doppia "etichetta_doppia[.]ir:6: ${_vc_ir_v}'L1:': etichetta scritta due volte")
set(_vc_ir_err_cade_oltre "cade_oltre[.]ir:7: verificatore: f cade oltre la sua ultima riga")
set(_vc_ir_err_confronto_costanti "confronto_costanti[.]ir:5: ${_vc_ir_v}'t1: bool = set 3 < 5': un confronto fra due costanti: lo calcola l'abbassamento")
set(_vc_ir_err_due_tipi "due_tipi[.]ir:6: ${_vc_ir_v}'t1: s33 = sub x, 1': un temporaneo con due tipi")
set(_vc_ir_err_istruzione_ignota "istruzione_ignota[.]ir:5: lettore: 'neg' non e' un'istruzione dell'IR")
set(_vc_ir_err_non_dichiarata "non_dichiarata[.]ir:5: lettore: 'y' non e' una variabile di f")
set(_vc_ir_err_temp_senza_tipo "temp_senza_tipo[.]ir:5: lettore: t1 nasce senza tipo: si scrive t1: T = [.][.][.]")
set(_vc_ir_err_memoria_diversa "memoria_diversa[.]ir:2: lettore: vc conosce solo 'memoria: puntatore 4, u32 4, s32 4, allineamento 4'")
set(_vc_ir_err_forall_esce "forall_esce[.]ir:6: ${_vc_ir_v}'goto L1': un salto entra in un forall o ne esce")
set(_vc_ir_err_forall_entra "forall_entra[.]ir:5: ${_vc_ir_v}'goto L1': un salto entra in un forall o ne esce")
set(_vc_ir_err_forall_ret "forall_ret[.]ir:6: ${_vc_ir_v}'ret 1': ret nel corpo di un forall")
set(_vc_ir_err_forall_variabile "forall_variabile[.]ir:10: ${_vc_ir_v}'s = t2': nel corpo di un forall si scrive 's', che non e' del suo giro")
set(_vc_ir_err_forall_indice "forall_indice[.]ir:6: lettore: 'i' nasconde la variabile della riga 5")
set(_vc_ir_err_forall_dopo "forall_dopo[.]ir:7: ${_vc_ir_v}'ret i': 'i' e' del forall della riga 5, e qui non si vede")
set(_vc_ir_err_forall_var_letta "forall_var_letta[.]ir:7: ${_vc_ir_v}'t1: u33 = add x, i': x, variabile del giro, letta senza essere scritta nel giro su ogni cammino")
set(_vc_ir_err_forall_var_esterna "forall_var_esterna[.]ir:9: ${_vc_ir_v}'x = j': nel corpo di un forall si scrive 'x', che non e' del suo giro")
set(_vc_ir_err_forall_var_fuori_posto "forall_var_fuori_posto[.]ir:7: lettore: le var stanno in testa alla funzione o al corpo di un forall")
set(_vc_ir_err_forall_temp_entra "forall_temp_entra[.]ir:7: ${_vc_ir_v}'t2: u32 = wrap[.]u32 t1': t1 ${_vc_ir_letto}")
set(_vc_ir_err_forall_temp_esce "forall_temp_esce[.]ir:8: ${_vc_ir_v}'t2: u32 = wrap[.]u32 t1': t1 ${_vc_ir_letto}")
set(_vc_ir_err_forall_livelli "forall_livelli[.]ir:9: ${_vc_ir_v}'forall e: u32 in \\[0, n[)]': piu' di 4 forall uno dentro l'altro")
set(_vc_ir_err_forall_indice_tipo "forall_indice_tipo[.]ir:5: ${_vc_ir_v}'forall p: ptr in \\[0, 4[)]': l'indice di un forall e' u32 o s32")
set(_vc_ir_err_forall_estremo_temp "forall_estremo_temp[.]ir:7: ${_vc_ir_v}'forall i: u32 in \\[0, t2[)]': gli estremi di un forall sono variabili o costanti")
set(_vc_ir_err_forall_estremo_tipo "forall_estremo_tipo[.]ir:5: ${_vc_ir_v}'forall i: u32 in \\[0, n[)]': il secondo estremo e' s32, ci vuole u32")
set(_vc_ir_err_forall_aperto "forall_aperto[.]ir:5: ${_vc_ir_v}'forall i: u32 in \\[0, n[)]': il forall non ha il suo endforall")
set(_vc_ir_err_endforall_solo "endforall_solo[.]ir:5: ${_vc_ir_v}'endforall': un endforall senza il suo forall")
set(_vc_ir_err_forall_parentesi "forall_parentesi[.]ir:5: lettore: ci vuole '[)]' al posto di \\]")
set(_vc_ir_err_local_ignota "local_ignota[.]ir:5: lettore: 'm' non e' una locale di f")
set(_vc_ir_err_local_doppia "local_doppia[.]ir:6: lettore: la locale 'm' e' scritta due volte")
set(_vc_ir_err_local_var "local_var[.]ir:5: lettore: 'm' e' gia' una variabile di f")
set(_vc_ir_err_local_misura "local_misura[.]ir:5: lettore: la misura di una locale e' un multiplo di 4 byte")
set(_vc_ir_err_local_fuori_posto "local_fuori_posto[.]ir:7: lettore: le local stanno in testa alla funzione")
set(_vc_ir_err_local_forall "local_forall[.]ir:6: lettore: le local stanno in testa alla funzione")
set(_vc_ir_err_addrlocal_tipo "addrlocal_tipo[.]ir:6: ${_vc_ir_v}'t1: u32 = addrlocal m': il risultato e' scritto u32, le regole danno ptr")
set(_vc_ir_err_copy_misura "copy_misura[.]ir:5: ${_vc_ir_v}'copy \\[p\\], \\[q\\], 6': copy copia un multiplo di 4 byte, almeno 4")
set(_vc_ir_err_copy_tipo "copy_tipo[.]ir:5: ${_vc_ir_v}'copy \\[p\\], \\[n\\], 8': la sorgente e' u32, ci vuole ptr")
set(_vc_ir_err_copy_offset "copy_offset[.]ir:5: lettore: ci vuole '\\]' al posto di [+]")
set(_vc_ir_err_local_parametro "local_parametro[.]ir:5: ${_vc_ir_v}'ret n': 'n' e' in memoria: si legge e si scrive con addrlocal")
set(_vc_ir_err_local_parametro_bool "local_parametro_bool[.]ir:4: lettore: un parametro in memoria e' u32, s32 o ptr")
set(_vc_ir_err_static_punto "static_punto[.]ir:3: lettore: 'f[.]n' e' la static di una funzione [(]il punto nel nome[)]: si scrive , static")
set(_vc_ir_err_zero_misura "zero_misura[.]ir:5: ${_vc_ir_v}'zero \\[p\\], 6': zero scrive un multiplo di 4 byte, almeno 4")
set(_vc_ir_err_zero_tipo "zero_tipo[.]ir:5: ${_vc_ir_v}'zero \\[n\\], 8': la destinazione e' u32, ci vuole ptr")
set(_vc_ir_err_nome_temporaneo "nome_temporaneo[.]ir:5: lettore: 't3' e' il nome di un temporaneo, non di una variabile")
foreach(caso temp_call temp_cammino temp_indietro tipo_scritto senza_wrap
             confronto_misto costante_fuori ptr_costante etichetta_mancante
             etichetta_doppia cade_oltre confronto_costanti due_tipi
             istruzione_ignota non_dichiarata temp_senza_tipo memoria_diversa
             nome_temporaneo forall_esce forall_entra forall_ret
             forall_variabile forall_indice forall_dopo forall_var_letta
             forall_var_esterna forall_var_fuori_posto forall_temp_entra
             forall_temp_esce forall_livelli forall_indice_tipo forall_estremo_temp
             forall_estremo_tipo forall_aperto endforall_solo forall_parentesi
             local_ignota local_doppia local_var local_misura local_fuori_posto
             local_forall addrlocal_tipo copy_misura copy_tipo copy_offset
             local_parametro local_parametro_bool static_punto zero_misura zero_tipo)
  add_test(NAME vc_ir_errore_${caso}
           COMMAND sh -c "\"$0\" --check \"$1\"; echo rc=$?"
                   $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/ir/errori/${caso}.ir)
  set_tests_properties(vc_ir_errore_${caso} PROPERTIES
    PASS_REGULAR_EXPRESSION "${_vc_ir_err_${caso}}\nrc=1\n")
endforeach()

# vc_esegui_* — I FERMI DELL'INTERPRETE (29/12/2026, §3.139). vc --esegui-ir
# esegue l'IR sui casi (la terza colonna dell'oracolo) e si ferma, con la
# riga di VC e il caso: fuori da ogni oggetto (a[4] su un array di 4), su una
# chiamata verso l'assembly, dopo il tetto di istruzioni (while (TRUE)).
set(_vc_esegui_fuori "tests/vc/esegui/fuori[.]c:12: esegui-ir: accesso a [0-9]+: fuori da ogni oggetto [(]il caso tests/vc/esegui/fuori[.]casi:3: leggi[(]4u[)][)]")
set(_vc_esegui_esterna "tests/vc/esegui/esterna[.]c:10: esegui-ir: chiamata a 'doppio': il corpo e' in assembly")
set(_vc_esegui_tetto "tests/vc/esegui/tetto[.]c:[0-9]+: esegui-ir: piu' di 10000000 istruzioni")
foreach(caso fuori esterna tetto)
  add_test(NAME vc_esegui_${caso}
           COMMAND sh -c "\"$0\" \"$1\" --esegui-ir \"$2\" 2>&1; echo rc=$?"
                   $<TARGET_FILE:vc> tests/vc/esegui/${caso}.c tests/vc/esegui/${caso}.casi
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(vc_esegui_${caso} PROPERTIES
                       PASS_REGULAR_EXPRESSION "${_vc_esegui_${caso}}.*rc=1")
endforeach()

# vc_forall_* — IL FORALL (01/01/2027, §3.142). Il 7b, 3b: il permesso di
# eseguire i giri in qualunque ordine (docs/proposta-vc.md, sezione 8, "Il
# forall"). Nessun .c lo produce: i test sono IR scritti a mano, in
# tests/vc/ir. sched_init e matrice sono forall veri: l'interprete li esegue
# controllando gli accessi, e vcpu_sim, dopo il passo forall -> ciclo, da' gli
# stessi numeri. pool_fill e' un ciclo, e scritto come forall (pool_fill_falso)
# l'interprete lo ferma al giro 1, sulla testa; accessi.ir ha gli altri tre
# modi di sbagliare (legge lo scritto, scrive il letto, scrive lo scritto) e
# un forall falso dentro uno vero; negativo nomina i giri col valore
# dell'indice, -1 e -2 (§3.144). livelli.ir: sei forall attraverso una
# chiamata si eseguono, venti fermano l'interprete al diciassettesimo (il
# tetto del verificatore, quattro, e' per funzione). giri.ir e' la traccia.
vc_object(t_vc_sched_init SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/ir/sched_init.ir)
vc_object(t_vc_matrice SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/ir/matrice.ir)
vasm_object(t_vc_forall_main SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_forall.vasm)
vasm_program(test_vc_forall OBJECTS t_vc_forall_main t_vc_sched_init t_vc_matrice)
vasm_check(vc_forall MODE DUMPS EXPECT "0 8 0 0 114 5 1 10 31 15" PROGRAM test_vc_forall)
set(_vc_forall_sched_init "^0\n8\nrc=0\n$")
set(_vc_forall_matrice "^114\n5\n1\n10\n31\n15\nrc=0\n$")
set(_vc_forall_pool_fill "^4\n1\nrc=0\n$")
set(_vc_forall_livelli "^32\nrc=0\n$")
foreach(caso sched_init matrice pool_fill livelli)
  add_test(NAME vc_forall_${caso}
           COMMAND sh -c "\"$0\" tests/vc/ir/${caso}.ir --esegui-ir tests/vc/ir/${caso}.casi 2>&1; echo rc=$?"
                   $<TARGET_FILE:vc>
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(vc_forall_${caso} PROPERTIES
                       PASS_REGULAR_EXPRESSION "${_vc_forall_${caso}}")
endforeach()
set(_vc_fa "esegui-ir: forall della riga")
set(_vc_forall_pool_fill_forall "tests/vc/ir/pool_fill[.]ir:31: ${_vc_fa} 66: il giro k=1 legge testa[+]8, scritto dal giro k=0 [(]il caso tests/vc/ir/pool_fill_forall[.]casi:1: riempi_forall[(][)][)]\nrc=1\n$")
set(_vc_forall_rovescia "tests/vc/ir/accessi[.]ir:23: ${_vc_fa} 17: il giro i=4 legge a[+]12, scritto dal giro i=3 [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_forall_spinge "tests/vc/ir/accessi[.]ir:41: ${_vc_fa} 32: il giro i=1 scrive a[+]4, letto dal giro i=0 [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_forall_sovrascrive "tests/vc/ir/accessi[.]ir:49: ${_vc_fa} 47: il giro i=1 scrive a, scritto dal giro i=0 [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_forall_annidato "tests/vc/ir/accessi[.]ir:60: ${_vc_fa} 55: il giro i=1 scrive a, scritto dal giro i=0 [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_forall_negativo "tests/vc/ir/accessi[.]ir:82: ${_vc_fa} 71: il giro j=-1 scrive a[+]4, letto dal giro j=-2 [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_forall_troppi "tests/vc/ir/livelli[.]ir:85: esegui-ir: piu' di 16 forall uno dentro l'altro, anche attraverso le chiamate [(]il caso [^)]*[)][)]\nrc=1\n$")
foreach(caso pool_fill_forall rovescia spinge sovrascrive annidato negativo troppi)
  if(caso STREQUAL "pool_fill_forall")
    set(_ir pool_fill)
    set(_casi pool_fill_forall)
  elseif(caso STREQUAL "troppi")
    set(_ir livelli)
    set(_casi livelli_troppi)
  else()
    set(_ir accessi)
    set(_casi accessi_${caso})
  endif()
  add_test(NAME vc_forall_${caso}
           COMMAND sh -c "\"$0\" tests/vc/ir/${_ir}.ir --esegui-ir tests/vc/ir/${_casi}.casi 2>&1; echo rc=$?"
                   $<TARGET_FILE:vc>
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(vc_forall_${caso} PROPERTIES
                       PASS_REGULAR_EXPRESSION "${_vc_forall_${caso}}")
endforeach()
add_test(NAME vc_forall_traccia
         COMMAND sh -c "\"$0\" tests/vc/ir/giri.ir --esegui-ir tests/vc/ir/giri.casi --traccia - > \"$1\" && diff -u tests/vc/ir/giri.txt \"$1\""
                 $<TARGET_FILE:vc> ${CMAKE_BINARY_DIR}/giri.txt
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
foreach(src sched_init matrice pool_fill accessi giri livelli locali locali_errori)
  add_test(NAME vc_giro_ir_${src}
           COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/vc_giro.cmake
                   -- $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/ir/${src}.ir
                   ${CMAKE_BINARY_DIR}/vc_giro/ir_${src})
endforeach()

# vc_locali_* — LE LOCALI IN MEMORIA NELL'IR (§3.145, il passo 8a, primo
# commit): local, addrlocal e copy (docs/proposta-vc.md, 4.9 e sezione 8).
# Nessun .c le produce ancora: locali.ir e' scritto a mano, e l'interprete e
# vcpu_sim danno gli stessi numeri. I fermi dell'interprete: una load di byte
# mai scritti (prova(0)), una copy che si sovrappone in parte, una copy da
# una locale scritta a meta', una locale usata dopo il suo ret, una locale
# della funzione scritta da due giri di un forall.
vc_object(t_vc_locali SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/ir/locali.ir)
vasm_object(t_vc_locali_main SOURCE ${CMAKE_SOURCE_DIR}/tests/test_vc_locali.vasm)
vasm_program(test_vc_locali OBJECTS t_vc_locali_main t_vc_locali)
vasm_check(vc_locali MODE DUMPS EXPECT "3 5 3 12 101 8 5 8200" PROGRAM test_vc_locali)
set(_vc_locali_esegui "^3\n5\n3\n12\n101\n8\n5\n8200\nrc=0\n$")
set(_vc_locali_mai_scritto "tests/vc/ir/locali[.]ir:110: esegui-ir: legge m[+]4, mai scritto [(]il caso tests/vc/ir/locali_mai_scritto[.]casi:1: prova[(]0u[)][)]\nrc=1\n$")
set(_vc_locali_sovrapposta "tests/vc/ir/locali_errori[.]ir:23: esegui-ir: copy di 8 byte da m a m[+]4: i due blocchi si sovrappongono in parte [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_locali_meta "tests/vc/ir/locali_errori[.]ir:32: esegui-ir: legge m[+]4, mai scritto [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_locali_persa "tests/vc/ir/locali_errori[.]ir:45: esegui-ir: accesso a [0-9]+: fuori da ogni oggetto [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_locali_zero_fuori "tests/vc/ir/locali_errori[.]ir:63: esegui-ir: zero di 8 byte a [0-9]+: fuori da ogni oggetto [(]il caso [^)]*[)][)]\nrc=1\n$")
set(_vc_locali_zero_poi "^0\nrc=0\n$")
set(_vc_locali_condivisa "tests/vc/ir/locali_errori[.]ir:53: esegui-ir: forall della riga 51: il giro i=1 scrive m, scritto dal giro i=0 [(]il caso [^)]*[)][)]\nrc=1\n$")
# Il frame: la zona delle locali si arrotonda a 8 (4.9). vcpu_sim non chiede
# allineamento, quindi lo dice solo il commento: usa() ha una locale di 4 byte
# e un frame di 8; misura() r15 e il parametro n in memoria, 16 (§3.146).
add_test(NAME vc_locali_frame
         COMMAND sh -c "\"$0\" tests/vc/ir/locali.ir -o \"$1\" && grep '^; frame' \"$1\""
                 $<TARGET_FILE:vc> ${CMAKE_BINARY_DIR}/vc_locali_frame.vasm
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(vc_locali_frame PROPERTIES PASS_REGULAR_EXPRESSION
  "\\; frame di 16 byte: r15, n 4 byte\n.*\\; frame di 8 byte: m 4 byte\n")
foreach(caso esegui mai_scritto sovrapposta meta persa condivisa zero_fuori zero_poi)
  if(caso STREQUAL "esegui")
    set(_ir locali)
    set(_casi locali)
  elseif(caso STREQUAL "mai_scritto")
    set(_ir locali)
    set(_casi locali_mai_scritto)
  else()
    set(_ir locali_errori)
    set(_casi locali_errori_${caso})
  endif()
  add_test(NAME vc_locali_${caso}
           COMMAND sh -c "\"$0\" tests/vc/ir/${_ir}.ir --esegui-ir tests/vc/ir/${_casi}.casi 2>&1; echo rc=$?"
                   $<TARGET_FILE:vc>
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(vc_locali_${caso} PROPERTIES
                       PASS_REGULAR_EXPRESSION "${_vc_locali_${caso}}")
endforeach()

# GLI ERRORI DI VC: rc 1, il file, la riga e il messaggio. int dal primo passo
# (sezione 3); gli altri dal secondo: le regole della sezione 3 sui boolean, le
# quattro decise il 27/12 (§3.127) e il return mancante; dal terzo le quattro
# di sint32 (§3.128); dal quinto quelle delle chiamate (§3.130); dal sesto
# quelle delle strutture e dei puntatori (§3.131); dal settimo quelle degli
# array e del for (§3.133). cond_intera passa anche da --check, che deve fermarsi
# sugli stessi errori.
set(_vc_err_int "int[.]c:5: 'int' non e' un tipo di VC: si scrive uint32 o sint32")
set(_vc_err_cond_intera "cond_intera[.]c:4: la condizione di 'if' non e' boolean: si confronta, per esempio n != 0u")
set(_vc_err_boolean_intero "boolean_intero[.]c:4: 'ok' e' boolean: ci vanno solo confronti, && [|][|] !, TRUE e FALSE")
set(_vc_err_boolean_aritmetica "boolean_aritmetica[.]c:5: '[+]' su un boolean: non e' VC")
set(_vc_err_locale_senza_valore "locale_senza_valore[.]c:4: 'x': una locale nasce con un valore")
set(_vc_err_nome_nascosto "nome_nascosto[.]c:6: 'x' nasconde la locale della riga 4")
set(_vc_err_if_senza_graffe "if_senza_graffe[.]c:5: dopo 'if [(][.][.][.][)]' ci vuole '{': le graffe sono obbligatorie")
set(_vc_err_assegnamento_espressione "assegnamento_espressione[.]c:6: '=': l'assegnamento e' un'istruzione, non un'espressione")
set(_vc_err_senza_return "senza_return[.]c:7: 'f' puo' arrivare in fondo senza return")
set(_vc_err_mescola_confronto "mescola_confronto[.]c:5: '<' fra un sint32 e un uint32: si converte con [(]uint32[)] o [(]sint32[)]")
set(_vc_err_mescola_valore "mescola_valore[.]c:5: 'u' e' uint32 e il valore e' sint32: la costante si scrive 0u")
set(_vc_err_meno_uint "meno_uint[.]c:4: '-' su un uint32: non e' VC [(]MISRA 10.1[)]")
set(_vc_err_costante_grande "costante_grande[.]c:4: '0x80000000' non sta in sint32: si scrive 0x80000000u")
set(_vc_err_cast_boolean "cast_boolean[.]c:5: '[(]uint32[)]' su un boolean: un boolean non diventa un numero")
set(_vc_err_ricorsione "ricorsione[.]c:9: la chiamata a 'dispari' chiude un ciclo: dispari -> pari -> dispari, e la ricorsione non e' VC [(]docs/proposta-vc[.]md, 4[.]2[)]")
set(_vc_err_chiamata_annidata "chiamata_annidata[.]c:9: 'g[(][.][.][.][)]' dentro un'espressione: una chiamata sta da sola, come istruzione, valore o condizione")
set(_vc_err_risultato_ignorato "risultato_ignorato[.]c:10: il valore di 'g' non e' usato: si scrive [(]void[)]g[(][.][.][.][)] [(]MISRA 17.7[)]")
set(_vc_err_dichiarazione_diversa "dichiarazione_diversa[.]c:5: 'g' non combacia con la dichiarazione della riga 3 [(]MISRA 8.3[)]")
set(_vc_err_dichiarazione_senza_nomi "dichiarazione_senza_nomi[.]c:3: 'g': i parametri di una dichiarazione hanno un nome [(]MISRA 8.2[)]")
set(_vc_err_void_valore "void_valore[.]c:9: 'niente' e' void: non ha un valore")
set(_vc_err_return_in_void "return_in_void[.]c:4: 'f' e' void: il return non ha valore")
set(_vc_err_argomenti "argomenti[.]c:9: 'g' vuole 2 argomenti, ne ha 1")
set(_vc_err_non_dichiarata "non_dichiarata[.]c:5: 'g' non e' dichiarata: in C99 una funzione si dichiara prima di chiamarla")
set(_vc_err_per_valore "per_valore[.]c:6: 'l': una struttura non si passa per valore: si passa un puntatore [(]LINK[*][)]")
set(_vc_err_ritorno_per_valore "ritorno_per_valore[.]c:6: 'f': una struttura non si restituisce per valore: si restituisce un puntatore [(]LINK[*][)]")
set(_vc_err_null_zero "null_zero[.]c:8: '==' fra un LINK[*] e un sint32: un puntatore si confronta con uno dello stesso tipo, o con NULL [(]MISRA 11[.]9[)]")
set(_vc_err_cast_non_primo "cast_non_primo[.]c:13: '[(]LINK[*][)]' da un HEAD[*]: fra puntatori si converte solo una struttura nel suo primo campo, e indietro [(]MISRA 11[.]3[)]")
set(_vc_err_cast_intero "cast_intero[.]c:8: '[(]uint32[)]' su un LINK[*]: un puntatore non diventa un numero [(]MISRA 11[.]4[)]")
set(_vc_err_aritmetica_puntatore "aritmetica_puntatore[.]c:8: '[+]' su un puntatore: l'aritmetica dei puntatori non e' VC [(]MISRA 18[.]4[)]")
set(_vc_err_indirizzo_boolean "indirizzo_boolean[.]c:6: '&b': un boolean in memoria non ancora in vc")
set(_vc_err_struttura_tipi_diversi "struttura_tipi_diversi[.]c:13: 'm' e' COPPIA e il valore e' LINK")
set(_vc_err_assegnamento_tipi_diversi "assegnamento_tipi_diversi[.]c:13: '[*]q' e' COPPIA e il valore e' LINK")
set(_vc_err_static_inizializzata "static_inizializzata[.]c:4: 'n': l'inizializzatore di una static non ancora in vc [(]parte a zero[)]")
set(_vc_err_static_boolean "static_boolean[.]c:4: 'fatto': un boolean in memoria non ancora in vc")
set(_vc_err_static_nasconde "static_nasconde[.]c:4: 'n' nasconde il parametro della riga 2")
set(_vc_err_static_nel_for "static_nel_for[.]c:5: una static si dichiara da sola in un blocco, non nel for")
set(_vc_err_locale_nasconde_static "locale_nasconde_static[.]c:7: 'n' nasconde la static della riga 4")
set(_vc_err_tipo_blocco_nasconde "tipo_blocco_nasconde[.]c:8: 'REC' e' gia' il nome di un tipo alla riga 2: un tipo ha un nome unico nel file [(]MISRA 5[.]6, 5[.]7[)]")
set(_vc_err_tipo_blocco_doppio "tipo_blocco_doppio[.]c:13: 'REC' e' gia' il nome di un tipo alla riga 4: un tipo ha un nome unico nel file [(]MISRA 5[.]6, 5[.]7[)]")
set(_vc_err_tipo_blocco_fuori "tipo_blocco_fuori[.]c:13: 'REC' e' un tipo del blocco della riga 6: qui non si vede")
set(_vc_err_zero_u "zero_u[.]c:8: 'r': si scrive [{] 0 [}]")
set(_vc_err_zero_due "zero_due[.]c:9: 'r': un inizializzatore fra graffe diverso da [{] 0 [}] non ancora in vc")
set(_vc_err_zero_intero "zero_intero[.]c:4: 'x': [{] 0 [}] e' solo per una struttura")
set(_vc_err_zero_static "zero_static[.]c:8: 'r': l'inizializzatore di una static non ancora in vc [(]parte a zero[)]")
set(_vc_err_parametro_inutilizzato "parametro_inutilizzato[.]c:3: 'b': un parametro inutilizzato [(]MISRA 2[.]7[)]: se lo e' apposta, si scrive [(]void[)]b\;")
set(_vc_err_void_locale "void_locale[.]c:5: [(]void[)] si scrive su un parametro [(]MISRA 2[.]7[)] o su una chiamata [(]MISRA 17[.]7[)]")
set(_vc_err_struttura_senza_valore "struttura_senza_valore[.]c:9: 'm': una locale nasce con un valore")
set(_vc_err_inizializzatore_globale "inizializzatore_globale[.]c:6: 'g': l'inizializzatore di una globale non ancora in vc [(]parte a zero[)]")
set(_vc_err_campo_inesistente "campo_inesistente[.]c:8: 'LINK' non ha il campo 'avanti'")
set(_vc_err_freccia_non_puntatore "freccia_non_puntatore[.]c:8: '->' su un uint32: ci vuole un puntatore a una struttura")
set(_vc_err_void_puntatore "void_puntatore[.]c:6: 'void[*]' non e' VC: un puntatore ha il tipo di cio' a cui punta")
set(_vc_err_cond_puntatore "cond_puntatore[.]c:8: la condizione di 'if' non e' boolean: si confronta, per esempio p != NULL")
set(_vc_err_indice_puntatore "indice_puntatore[.]c:8: '\\[\\]' su un puntatore: l'indice si usa su un array [(]4[.]3c[)]")
set(_vc_err_indice_fuori "indice_fuori[.]c:9: 'a\\[8\\]': fuori dall'array, che ha 8 elementi")
set(_vc_err_parametro_array "parametro_array[.]c:6: 'a': un parametro si scrive uint32[*] a, non uint32 a\\[\\]")
set(_vc_err_array_locale "array_locale[.]c:8: 'a': un array locale non ancora in vc")
set(_vc_err_array_campo "array_campo[.]c:8: 'v': un array in una struttura non ancora in vc")
set(_vc_err_array_2d "array_2d[.]c:6: 'm': un array di array non ancora in vc")
set(_vc_err_array_assegnato "array_assegnato[.]c:10: 'a' e' un array: un array non si assegna [(]nemmeno in C[)]")
set(_vc_err_piu_piu_puntatore "piu_piu_puntatore[.]c:8: '[+][+]' su un puntatore: non ancora in vc [(]rimandato, 4[.]3c[)]")
set(_vc_err_incremento_espressione "incremento_espressione[.]c:8: '[+][+]' dentro un'espressione: x[+][+] sta da solo, come istruzione [(]MISRA 13[.]3[)]")
set(_vc_err_for_senza_campo "for_senza_campo[.]c:8: il for ha tre campi: il ciclo infinito si scrive while [(]TRUE[)]")
set(_vc_err_indice_boolean "indice_boolean[.]c:9: l'indice di 'a' e' boolean: un indice e' uint32 o sint32")
set(_vc_err_extern_senza_misura "extern_senza_misura[.]c:6: 'a': un array ha la sua misura, anche extern [(]extern T a\\[N\\].[)]")
set(_vc_err_indirizzo_array "indirizzo_array[.]c:9: '&a' su un array: si scrive &a\\[0\\], o a")
set(_vc_err_stella_piu_piu "stella_piu_piu[.]c:8: '[*]p[+][+]' in C e' [*][(]p[+][+][)], e cambia p: per cambiare [*]p si scrive [(][*]p[)][+][+]")
set(_vc_err_senza_tag "senza_tag[.]c:2: la struttura ha un tag uguale al suo nome: typedef struct T [{] [.][.][.] [}] T.")
foreach(caso int cond_intera boolean_intero boolean_aritmetica
             locale_senza_valore nome_nascosto if_senza_graffe
             assegnamento_espressione senza_return
             mescola_confronto mescola_valore meno_uint costante_grande
             cast_boolean
             ricorsione chiamata_annidata risultato_ignorato
             dichiarazione_diversa dichiarazione_senza_nomi void_valore
             return_in_void argomenti non_dichiarata
             per_valore ritorno_per_valore indirizzo_boolean
             struttura_tipi_diversi assegnamento_tipi_diversi struttura_senza_valore
             static_inizializzata static_boolean static_nasconde static_nel_for
             locale_nasconde_static tipo_blocco_nasconde tipo_blocco_doppio
             tipo_blocco_fuori zero_u zero_due zero_intero zero_static
             parametro_inutilizzato void_locale
             null_zero cast_non_primo cast_intero
             aritmetica_puntatore inizializzatore_globale
             campo_inesistente freccia_non_puntatore void_puntatore
             cond_puntatore senza_tag
             indice_puntatore indice_fuori parametro_array array_locale
             array_campo array_2d array_assegnato piu_piu_puntatore
             incremento_espressione for_senza_campo indice_boolean
             extern_senza_misura indirizzo_array stella_piu_piu)
  add_test(NAME vc_errore_${caso}
           COMMAND sh -c "\"$0\" \"$1\" -o \"$2\"; echo rc=$?"
                   $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/errori/${caso}.c
                   ${CMAKE_BINARY_DIR}/vc_errore_${caso}.vasm)
  set_tests_properties(vc_errore_${caso} PROPERTIES
    PASS_REGULAR_EXPRESSION "${_vc_err_${caso}}\nrc=1\n")
endforeach()
add_test(NAME vc_check_errore
         COMMAND sh -c "\"$0\" --check \"$1\"; echo rc=$?"
                 $<TARGET_FILE:vc> ${CMAKE_SOURCE_DIR}/tests/vc/errori/cond_intera.c)
set_tests_properties(vc_check_errore PROPERTIES
  PASS_REGULAR_EXPRESSION "${_vc_err_cond_intera}\nrc=1\n")

# L'ORACOLO (27/12/2026, §3.129): i tre sorgenti VC compilati anche da gcc
# -m32, chiamati coi casi del loro .casi, e i risultati confrontati uno per
# uno con quelli di vc su vcpu_sim (cmake/vc.cmake). Si aggiunge ai test coi
# numeri scritti a mano, non li sostituisce. Visto rosso senza il generatore,
# e coi mutanti: uno per passo di vc (niente zext32, && come ||, confronti
# senza segno) e uno del generatore (gli argomenti sint32 estesi con zeri).
vc_oracolo(aritmetica SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/aritmetica.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/aritmetica.casi)
vc_oracolo(controllo  SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/controllo.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/controllo.casi)
vc_oracolo(segno      SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/segno.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/segno.casi)
vc_oracolo(chiamate   SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/chiamate.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/chiamate.casi)
vc_oracolo(strutture  SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/strutture.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/strutture.casi)
vc_oracolo(array      SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/array.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/array.casi)
vc_oracolo(locali     SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/locali.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/locali.casi)
vc_oracolo(statiche   SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/statiche.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/statiche.casi)
vc_oracolo(blocchi    SOURCE ${CMAKE_SOURCE_DIR}/tests/vc/blocchi.c
                      CASI   ${CMAKE_SOURCE_DIR}/tests/vc/blocchi.casi)
# vc_statiche_simboli — LA STATIC NEL .VASM (§3.147): _S1, _S2... nel .data,
# col nome dell'IR in commento, e senza .global: nessun altro file la vede.
add_test(NAME vc_statiche_simboli
         COMMAND sh -c "\"$0\" tests/vc/statiche.c -o \"$1\" && grep -A1 '^; prossimo[.]n' \"$1\" && grep -c '^_S[0-9]*: [.]space' \"$1\" && grep -c '[.]global _S' \"$1\"; true"
                 $<TARGET_FILE:vc> ${CMAKE_BINARY_DIR}/vc_statiche_simboli.vasm
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(vc_statiche_simboli PROPERTIES PASS_REGULAR_EXPRESSION
  "^\\; prossimo[.]n, 4 byte\n_S1: [.]space 1\n9\n0\n$")
add_test(NAME ld_mmio COMMAND vcpu_sim -I ${CMAKE_SOURCE_DIR}/hal/interface
                              ${CMAKE_SOURCE_DIR}/tests/test_ld_mmio.vasm)
set_tests_properties(ld_mmio PROPERTIES
  PASS_REGULAR_EXPRESSION "doubleword load nell'MMIO a 0x100030, istruzione 3"
  FAIL_REGULAR_EXPRESSION "r1 = 2")

# test_tetto — IL TETTO DI BYTE DI vasm_check (26/10/2026, §3.105). Un programma
# che stampa per sempre, dentro il vero vasm_check.cmake: deve fermarsi a
# 16 MiB col messaggio, in ~1,4 s e ~20 MB. Visto rosso con vasm_check di
# prima: nessun messaggio, la memoria che sale finche' non lo uccide il tempo.
add_test(NAME tetto
         COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/vasm_check.cmake
                 -- DUMPS 7 $<TARGET_FILE:vcpu_sim> ${CMAKE_SOURCE_DIR}/tests/test_tetto.vasm)
set_tests_properties(tetto PROPERTIES
  PASS_REGULAR_EXPRESSION "superato il tetto di 16777216 byte")

# test_intd — IL DISTRIBUTORE DELLE INTERRUZIONI (29/09/2026, §3.79). La CPU 0
# manda la linea della tastiera alla CPU 1, e un tasto a 500 cicli arriva la'.
#   cpu0:1    la destinazione, riletta
#   cpu1:97   il carattere, letto nell'ISR della CPU 1
#   cpu1:1    la causa: CAUSE_KBD
# L'attesa della CPU 1 e' limitata. Visto rosso ignorando il distributore:
# "cpu0:1 cpu1:0 cpu1:0", la trap non arriva a nessuno.
vasm_object(t_intd0    SOURCE ${CMAKE_SOURCE_DIR}/tests/test_intd0.vasm
                       INTERFACES vinc_hal)
vasm_object(t_intd1    SOURCE ${CMAKE_SOURCE_DIR}/tests/test_intd1.vasm
                       INTERFACES vinc_hal)
vasm_program(test_intd0 OBJECTS t_intd0)
vasm_program(test_intd1 OBJECTS t_intd1)
get_target_property(_intd1_vx test_intd1 VASM_OUTPUT)
vasm_check(intd       MODE DUMPS PROGRAM test_intd0 ARGS ${_intd1_vx} --kbd 500:a
           EXPECT "cpu0:1 cpu1:97 cpu1:1")

# test_due_irq — LA SECONDA SORGENTE DI INTERRUZIONE (14/09/2026, §3.67).
#
# Fino a oggi la macchina ne aveva UNA, il timer, e la tastiera si interrogava.
# Adesso anche il tasto interrompe, e il vettore scopre chi e' stato leggendo la
# CAUSA -- come mcause su RISC-V, non un vettore per sorgente.
#
# I tre numeri sono derivabili a mano e dicono quattro cose:
#   65  'A' preso col POLLING, perche' arriva a 200 cicli quando la tastiera
#       non e' ancora armata: NASCE SPENTA, ed e' cio' che impedisce a
#       test_events -- che la interroga senza installare un vettore -- di
#       finire su un handler che non c'e';
#   66  'B' preso dall'ISR: l'interrupt scatta davvero, e la causa lo distingue
#       dal timer che nel frattempo batte;
#    1  una sola trap del tasto, cioe' l'ISR ha LETTO KBD_DATA. Il flag lo
#       abbassa la lettura e non la trap: un'ISR che non legge se la ritrova
#       subito, e il contatore sarebbe esploso.
#
# Ed e' il primo programma del progetto la cui ISR torna con una `reti` SECCA,
# senza commutare niente: una delle tre uscite che §12.4 prevede, e che fino a
# ieri esisteva solo nella documentazione.
#
# A file singolo e senza HAL ne' kernel, di proposito: qui si prova la MACCHINA,
# e metterci in mezzo il kernel vorrebbe dire provare due cose insieme senza
# sapere quale ha ceduto.
vasm_check(due_irq    MODE DUMPS EXPECT "65 66 1"
           IFLAGS -I$<TARGET_PROPERTY:vinc_hal,INTERFACE_INCLUDE_DIRECTORIES>
           ARGS --kbd "200:A,600:B"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_due_irq.vasm)

# test_ifdef — l'assemblaggio condizionale (13/09/2026, §3.44).
#
# DUE RIGHE, UN SORGENTE SOLO, ed e' il punto: un test solo proverebbe che il
# filtro fa qualcosa, non che SCEGLIE. La differenza fra le due sequenze attese
# e' tutta prodotta dal `-D MARKS` della seconda.
#
# Il -D sta in IFLAGS e non in ARGS perche' le due cose vanno in due momenti
# diversi, come gli -I: questo lo vuole l'ASSEMBLER, ARGS lo vuole la macchina.
# Qui la distinzione non e' una sottigliezza — e' l'intera cosa in prova.
#
# Sta in modalita' legacy a file singolo di proposito, come test_include: il
# soggetto e' l'assembler, e il percorso `asm`/`ld` passa per lo stesso filtro
# (inc_next_line e' unico per costruzione), quindi linkarlo non proverebbe
# niente di piu'.
vasm_check(ifdef_off  MODE DUMPS EXPECT "2 21 1 222 8"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_ifdef.vasm)
vasm_check(ifdef_on   MODE DUMPS EXPECT "1 11 0 7 111 8"
           IFLAGS -D MARKS
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_ifdef.vasm)

# test_kbd — il primo device del progetto, letto in polling (11/09/2026).
#
# I cinque numeri sono derivabili a mano dalla traccia: 'a'+'b'+'c' = 294, e
# 'y' = 121 e' il secondo dei due che arrivano allo stesso ciclo. Che un test
# che dipende dal MONDO sia deterministico e' il punto dell'esercizio: lo stato
# del device e chi lo riempie sono separati, e qui l'alimentatore e' una traccia
# che vive nel tempo SIMULATO. Un thread che legge stdin sara' il secondo
# alimentatore, e questo test continuera' a girare identico.
#
# La distanza fra il terzo carattere (300) e la coppia (2000) e' quella che
# rende osservabile il flag abbassato dalla lettura: senza, il caso interessante
# potrebbe non capitare mai.
# test_clock — l'OROLOGIO DI SISTEMA, un free running counter in ms (15/09/2026).
#
# Il tempo che un programma poteva misurare era il CONTEGGIO DEI RISVEGLI, e non
# e' la stessa cosa: il tick si consegna in ritardo (§3.71) e il ritardo non si
# recupera, quindi N tick valgono N periodi PIU' la somma delle latenze. Con un
# orologio "sono passati 10,5 ms" diventa una frase scrivibile.
#
# I quattro numeri provano tre proprieta' distinte, e la terza non segue dalle
# prime due: che conti MILLISECONDI (il prescaler e' quello dichiarato), che
# LEGGERLO NON ABBIA EFFETTO -- al contrario di KBD_DATA, che consuma il dato --
# e che sia FREE RUNNING, cioe' che fra la prima e l'ultima lettura non riparta.
# Un contatore che qualcuno azzerasse passerebbe i primi due e non il terzo.
#
# Il ritardo e' di 300.000 cicli ESATTI, e l'esattezza serve: il registro vale
# floor(cicli/100.000), quindi una differenza e' indipendente dalla fase solo se
# il ritardo e' un multiplo intero del millisecondo. Il conto sta nel sorgente,
# istruzione per istruzione.
#
# A file singolo come test_kbd e test_due_irq: il soggetto e' la MACCHINA.
vasm_check(clock      MODE DUMPS EXPECT "0 3 3 6"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_clock.vasm)

# test_cmp — I COMPARATORI sull'orologio (15/09/2026, §3.72).
#
# Un contatore che sale sempre e due registri confrontati con lui: e'
# mtime/mtimecmp di RISC-V. Due canali perche' il bersaglio e' un ibrido
# foreground/background, e con uno solo il secondo regime non sarebbe nemmeno
# esprimibile -- quindi non provabile, e un percorso che nessun test esercita
# marcisce.
#
# I quattro numeri provano quattro cose, e la terza e' la piu' importante:
#   121  l'ORDINE dei tre spari: canale 0, canale 1, canale 0. Il canale 1 e'
#        armato per PRIMO con la scadenza piu' lontana, quindi se l'ordine
#        fosse quello di armamento invece che di scadenza si vedrebbe
#     3  ms fra l'armamento e lo sparo del canale 0: la scadenza e' quella
#        chiesta, e il confronto e' su millisecondi
#     6  lo stesso per il canale 1, misurato dallo STESSO riferimento: i due
#        canali sono indipendenti
#     0  una scadenza scritta NEL PASSATO spara subito. Con `==` invece di
#        `>=` non sparerebbe mai piu' -- il bug classico di mtimecmp -- e il
#        programma non terminerebbe affatto. E' l'asserzione che tiene in piedi
#        la scelta di confrontare una DIFFERENZA invece di un valore
#
# A file singolo come test_clock e test_kbd: il soggetto e' la MACCHINA.
vasm_check(cmp        MODE DUMPS EXPECT "121 3 6 0"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_cmp.vasm)

# test_bases — LE DUE BASI DEI TEMPI (29/09/2026, §3.73). Il canale 0 confronta
# sui CICLI, il canale 1 sui MILLISECONDI, armati insieme.
#   2   CAUSE_CMP0: spara prima il canale sui cicli (scadenza a +500 cicli)
#   8   lo scarto fra scadenza e ISR, IN CICLI: la consegna si VEDE
#   3   CAUSE_CMP1: poi quello sui millisecondi (scadenza a +2 ms)
#   0   lo STESSO scarto in millisecondi: zero, perche' 8 cicli su 100.000 non
#       si vedono. E' l'argomento per cui le basi sono due, non un dettaglio
#   2   i cicli allo sparo / 100.000: il canale in ms ha aspettato 200.000 cicli
#       mentre l'altro ne aspettava 500
# Il terzo e il quarto numero sono la coppia che conta. Il timeout serve: se il
# bit di base fosse ignorato, il canale 0 aspetterebbe 500 ms e il programma
# resterebbe appeso invece di fallire.
vasm_check(bases      MODE DUMPS EXPECT "2 8 3 0 2"
           IFLAGS -I$<TARGET_PROPERTY:vinc_hal,INTERFACE_INCLUDE_DIRECTORIES>
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_bases.vasm)

# test_srai — LO SHIFT ARITMETICO (29/09/2026, §3.73). `srli` su un negativo non
# e' una divisione, `div` costa 20 cicli e questo 1.
#   -8 -8   `srai` e `div` coincidono sul multiplo esatto (-64, 8)
#   2305843009213693944   cosa dava `srli`: il pattern letto senza segno
#   -9 -8   e NON coincidono altrove: srai va al floor, div tronca verso zero
#   8       sui positivi sono la stessa cosa
# La coppia -9 / -8 e' dichiarata di proposito: la prima stesura del test
# asseriva che `srai` e `div` coincidessero sempre, che e' comodo e falso.
vasm_check(srai       MODE DUMPS EXPECT "-8 -8 2305843009213693944 -9 -8 8"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_srai.vasm)

# test_aritmetica — L'ARITMETICA INTERA MODULO 2^64 (24/12/2026, §3.111). Dove
# il risultato modulo 2^64 esiste la macchina lo da': i trabocchi di add, addi,
# sub, mul e slli, srai di 63, e INT64_MIN / -1 = INT64_MIN col resto 0, come
# RV64. I numeri sono spiegati nel sorgente. Visto rosso col simulatore di
# prima: SIGFPE (rc 136) sulla div, e srai di 63 su INT64_MIN dava 1. Gli altri
# erano gia' giusti, per caso: col gcc e -fsanitize=undefined si vedono tutti.
vasm_check(aritmetica MODE DUMPS
           EXPECT "-9223372036854775808 -9223372036854775808 9223372036854775807 -2 -9223372036709301616 -9223372036854775808 -6 -1 -1 0 -3 -1 -9223372036854775808 0"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_aritmetica.vasm)

# .supertask — IL SUPER TASK E' AL PIU' UNO, e lo dice il BUILD (27/09/2026,
# §3.75). Due test che PASSANO SE LA TOOLCHAIN RIFIUTA, e il rifiuto va letto
# nel messaggio e non nel solo exit code: un `ld` che fallisse per un'altra
# ragione passerebbe per buono.
#
#   supertask_link  lo stesso sorgente assemblato in DUE oggetti: ognuno
#                   definisce il globale `super_tcb`, e `ld` si ferma
#   supertask_asm   due .supertask nello stesso file: si ferma l'assembler
#
# Sono le due reti che il simbolo globale da' gratis. Quella che NON da' -- una
# `sw` scritta a mano su TCB.nopreempt di un altro TCB -- resta una regola di
# disciplina, dichiarata in tcb.vinc.
vasm_object(st_uno_a SOURCE ${CMAKE_SOURCE_DIR}/tests/test_supertask_uno.vasm
                     INTERFACES vinc_tcb)
vasm_object(st_uno_b SOURCE ${CMAKE_SOURCE_DIR}/tests/test_supertask_uno.vasm
                     INTERFACES vinc_tcb)
add_custom_target(st_uno_oggetti ALL)
add_dependencies(st_uno_oggetti st_uno_a st_uno_b)
add_test(NAME supertask_link
         COMMAND vcpu_sim ld ${VASM_BINARY_DIR}/st_uno_a.vo ${VASM_BINARY_DIR}/st_uno_b.vo
                 -o ${CMAKE_BINARY_DIR}/st_doppio.vx)
set_tests_properties(supertask_link PROPERTIES
                     PASS_REGULAR_EXPRESSION "duplicate global 'super_tcb'")
add_test(NAME supertask_asm
         COMMAND vcpu_sim asm ${CMAKE_SOURCE_DIR}/tests/test_supertask_due.vasm
                 "-I$<JOIN:$<TARGET_PROPERTY:vinc_tcb,INTERFACE_INCLUDE_DIRECTORIES>,;-I>"
                 -o ${CMAKE_BINARY_DIR}/st_due.vo
         COMMAND_EXPAND_LISTS)
set_tests_properties(supertask_asm PROPERTIES
                     PASS_REGULAR_EXPRESSION "the super task is at most one")

# ---------------------------------------------------------------------------
#  IL FILE DI COLLOCAZIONE (29/09/2026, la tappa 3). Il perche' e la forma
#  stanno in cima a include/locator.h.
#
#  Il primo test e' il solo POSITIVO, e dice la cosa che conta di questa fetta:
#  un file scritto a mano che dichiara il layout di sempre da' un .vx IDENTICO
#  BYTE PER BYTE a quello linkato senza -T. Cioe' le basi sono uscite dal C e
#  sono entrate in un file senza che nessun programma si muova -- ed e' anche la
#  prova che il file incorporato (`ld --verbose`) e tests/vld/board.vld
#  dichiarano la stessa cosa. Il soggetto e' `multi`, che sono DUE moduli:
#  la concatenazione dentro una regione e' esercitata.
#
#  Gli altri cinque PASSANO SE IL LINKER RIFIUTA, e il rifiuto si legge nel
#  messaggio e non nell'exit code -- un `ld` che fallisse per un'altra ragione
#  passerebbe per buono (e' il metodo dei due test del super task, qui sopra).
#  Ognuno e' una regola che la macchina impone e che il file puo' violare:
#
#    codice_spostato   ORIGIN di una regione CODE diverso da 0: il PC indicizza
#                      prog[] da zero, quindi l'immagine non sarebbe caricabile
#    dato_a_zero       ORIGIN 0 su una regione DATA: e' il guard del NULL, che
#                      fino a oggi era una costante C dentro il linker
#    regione_ignota    una sezione collocata in una regione non dichiarata
#    stretta           una regione che TRABOCCA. Per i dati non era controllato
#                      affatto: la somma dei moduli non la guardava nessuno, e
#                      vx_load copia data_count byte in un buffer di MEM_SIZE
#    sovrapposte       due regioni dello STESSO spazio che si sovrappongono
# ---------------------------------------------------------------------------
set(VLD ${CMAKE_SOURCE_DIR}/tests/vld)
add_custom_command(
  OUTPUT  ${CMAKE_BINARY_DIR}/multi_vld.vx
  COMMAND vcpu_sim ld ${VASM_BINARY_DIR}/multi_main.vo ${VASM_BINARY_DIR}/multi_saxpy.vo
          -T ${VLD}/board.vld -p cpu0 -o ${CMAKE_BINARY_DIR}/multi_vld.vx
  DEPENDS vcpu_sim multi ${VLD}/board.vld
  COMMENT "ld   multi_vld.vx (-T board.vld)"
  VERBATIM)
add_custom_target(multi_via_vld ALL DEPENDS ${CMAKE_BINARY_DIR}/multi_vld.vx)
add_test(NAME locator_identico
         COMMAND ${CMAKE_COMMAND} -E compare_files
                 ${VASM_BINARY_DIR}/multi.vx ${CMAKE_BINARY_DIR}/multi_vld.vx)

# Le due regole di .shared, viste rosse. La prima e' il "non si inizializza": un
# valore iniziale portato da due immagini si scriverebbe due volte. La seconda e'
# che un programma a FILE SINGOLO non passa dal linker, quindi non ha un file di
# collocazione -- e l'indirizzo di una variabile condivisa lo decide quello:
# meglio dirlo che collocarla a caso.
add_test(NAME locator_shared_init
         COMMAND vcpu_sim asm ${CMAKE_SOURCE_DIR}/tests/test_shared_init.vasm
                 -o ${CMAKE_BINARY_DIR}/shared_init.vo)
set_tests_properties(locator_shared_init PROPERTIES
                     PASS_REGULAR_EXPRESSION "la RAM condivisa non si inizializza")
add_test(NAME locator_shared_legacy
         COMMAND vcpu_sim ${CMAKE_SOURCE_DIR}/tests/test_amp_shared.vasm)
set_tests_properties(locator_shared_legacy PROPERTIES
                     PASS_REGULAR_EXPRESSION "[.]shared vuole il linker")

foreach(caso codice_spostato dato_a_zero regione_ignota stretta sovrapposte)
  add_test(NAME locator_${caso}
           COMMAND vcpu_sim ld ${VASM_BINARY_DIR}/multi_main.vo ${VASM_BINARY_DIR}/multi_saxpy.vo
                   -T ${VLD}/${caso}.vld -o ${CMAKE_BINARY_DIR}/locator_${caso}.vx)
endforeach()
set_tests_properties(locator_codice_spostato PROPERTIES
                     PASS_REGULAR_EXPRESSION "regione CODE 'PM' ha ORIGIN 4: puo' essere solo 0")
set_tests_properties(locator_dato_a_zero PROPERTIES
                     PASS_REGULAR_EXPRESSION "regione DATA 'LOCAL' ha ORIGIN 0: l'indirizzo 0 resta NULL")
set_tests_properties(locator_regione_ignota PROPERTIES
                     PASS_REGULAR_EXPRESSION "sezione '.data' va nella regione 'SCRATCHPAD', che non e' dichiarata")
set_tests_properties(locator_stretta PROPERTIES
                     # Non il numero di istruzioni di `multi`: qui si asserisce
                     # che il traboccamento si VEDA, non quanto e' grande multi.
                     PASS_REGULAR_EXPRESSION "regione 'PM' trabocca: [0-9]+ istruzioni, ne tiene 4")
set_tests_properties(locator_sovrapposte PROPERTIES
                     PASS_REGULAR_EXPRESSION "regioni 'LOCAL' e 'BUFFER' si sovrappongono")

vasm_check(kbd        MODE DUMPS EXPECT "0 294 0 3 121"
           IFLAGS -I$<TARGET_PROPERTY:vinc_hal,INTERFACE_INCLUDE_DIRECTORIES>
           ARGS   --kbd "100:a,200:b,300:c,2000:x,2000:y"
           SOURCE ${CMAKE_SOURCE_DIR}/tests/test_kbd.vasm)

# I 13 programmi di standalone/ devono continuare a girare da soli: qui si
# verifica che nessuno vada in errore, non cosa stampano (solo saxpy ha
# un'invariante numerica dichiarata, ed e' il test qui sopra). Tutti con
# --vettoriale (§3.123): sono gli esempi del manuale, otto su tredici usano i
# vettori, e girano sulla macchina che li ha.
file(GLOB STANDALONE ${CMAKE_SOURCE_DIR}/standalone/*.vasm)
foreach(src ${STANDALONE})
  get_filename_component(nm ${src} NAME_WE)
  add_test(NAME standalone_${nm} COMMAND vcpu_sim --vettoriale ${src})
endforeach()

# ---------------------------------------------------------------------------
#  La PAGINA di tools/trace.py, eseguita (13/09/2026, §3.49).
#
#  Era l'unico pezzo del progetto che si spediva LETTO invece che provato, e
#  gli e' costato quattro difetti -- fra cui uno che faceva sparire un task
#  intero dal disegno. Dal 12/09 c'e' il modo di eseguirla (gjs piu' il DOM
#  finto di tools/trace_dom.js), ma era una RICETTA in testa a un file, cioe'
#  una verifica che si esegue a mano -- e una verifica che si esegue a mano e'
#  una che qualcuno prima o poi non esegue. §4 dice esattamente questo delle
#  invarianti prima che diventassero ctest.
#
#  SU PIU' PROGRAMMI, e non e' zelo: i difetti di quella pagina sono tutti
#  della forma "funziona su quello per cui e' stata scritta". I cinque qui
#  sotto sono scelti per FORMA, non per copertura:
#     tmgr_marks  strumentato: marcatore, finestre e preemption
#     coop        nessun interrupt, IE = 0 per tutta la vita: niente tick
#     vectors     il piu' lungo, e con due task vettoriali
#     multi       nessun kernel: niente task, niente ISR, solo il boot
#     events      l'unico con gli EVENTI PUNTUALI della macchina (14/09/2026)
#
#  L'ULTIMO E' ARRIVATO TARDI, e vale la pena dire perche'. Il 14/09 le corsie
#  del marcatore sono entrate nel diagramma principale (§3.59), e fra queste
#  quella della macchina -- che nessuno dei quattro programmi di sopra produce.
#  Cioe': una corsia nuova, disegnata da codice nuovo, e nessun test che la
#  vedesse. Esattamente la forma di difetto che questa serie esiste per
#  prendere, ricreata mentre la si correggeva.
#
#  Vuole il suo ALIMENTATORE: test_events e' guidato dalla tastiera e senza i
#  tasti non termina (§3.39). Le opzioni della macchina vanno dopo un `--`.
#
#  OPZIONALE: senza gjs questi test non esistono, e ctest resta verde. Meglio
#  un test che manca di un test che fallisce per l'ambiente.
# ---------------------------------------------------------------------------
find_program(GJS_EXE gjs)
if(GJS_EXE)
  set(_tc ${CMAKE_SOURCE_DIR}/tools/trace_check.sh)
  foreach(p tmgr_marks coop)
    add_test(NAME trace_${p}
             COMMAND ${_tc} ${CMAKE_BINARY_DIR} ${VASM_BINARY_DIR}/test_${p}.vx)
  endforeach()
  add_test(NAME trace_multi
           COMMAND ${_tc} ${CMAKE_BINARY_DIR} ${VASM_BINARY_DIR}/multi.vx
                   -- --vettoriale)
  add_test(NAME trace_events
           COMMAND ${_tc} ${CMAKE_BINARY_DIR} ${VASM_BINARY_DIR}/test_events.vx
                   -- --kbd "2000:a,6000:b,10000:c,14000:d,18000:e")
else()
  message(STATUS "gjs non trovato: i test della pagina di traccia non ci sono")
endif()

# Il manifesto delle configurazioni, per chi sta fuori dal build: quale
# programma e' strumentato e quale no. Lo legge tools/scheduler_facts.py, che
# per regola raccoglie i numeri SOLO dai programmi puliti -- e lo chiede qui
# invece di dedurlo dal suffisso di un nome.
#
# In FONDO, dopo ogni vasm_program: la proprieta' globale che raccoglie le
# righe si legge quando e' piena.
vasm_write_manifest(${VASM_BINARY_DIR}/configs.txt)

# IL TETTO anche per gli add_test scritti a mano in QUESTA cartella (errori,
# posizioni, locator, trace...): quelli di vasm_check ce l'hanno gia'
# (cmake/vasm.cmake, VASM_TEST_TIMEOUT). In fondo, quando ci sono tutti.
get_property(_tutti DIRECTORY PROPERTY TESTS)
foreach(t ${_tutti})
  get_test_property(${t} TIMEOUT _to)
  if(NOT _to)
    set_tests_properties(${t} PROPERTIES TIMEOUT ${VASM_TEST_TIMEOUT})
  endif()
endforeach()
