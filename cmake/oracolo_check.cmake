# ---------------------------------------------------------------------------
#  oracolo_check.cmake — l'oracolo: gcc contro vc, un numero alla volta
#  (27/12/2026, §3.129; la terza colonna, l'IR, §3.139). Invocato da
#  vc_oracolo() in cmake/vc.cmake:
#
#      cmake -P oracolo_check.cmake -- <casi> <eseguibile gcc> <vcpu_sim> <vx>
#                                       <vc> <sorgente>
#
#  L'eseguibile di gcc stampa un numero per riga; vcpu_sim stampa i `dumps`
#  ("r1 = 5"); vc --esegui-ir esegue l'IR dello stesso sorgente e stampa un
#  numero per riga. Le tre sequenze devono essere uguali, e lunghe quanto i
#  casi. Se no il messaggio dice QUALE chiamata, con i tre valori, e quale
#  parte di vc guardare (docs/proposta-vc.md, sezione 8):
#
#      gcc != IR = vcpu_sim    l'abbassamento: l'IR stesso e' sbagliato
#      gcc = IR != vcpu_sim    il backend
#      gcc = vcpu_sim != IR    l'interprete: la semantica scritta
#
#  Le uscite vanno su file nella cartella di build, sotto `ulimit -f`, come in
#  vasm_check.cmake (§3.105): un programma che stampa per sempre non riempie la
#  RAM del VPS.
# ---------------------------------------------------------------------------

set(argv "")
set(after_sep FALSE)
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(i RANGE 0 ${last})
  if(after_sep)
    list(APPEND argv "${CMAKE_ARGV${i}}")
  elseif("${CMAKE_ARGV${i}}" STREQUAL "--")
    set(after_sep TRUE)
  endif()
endforeach()
list(LENGTH argv n_argv)
if(NOT n_argv EQUAL 6)
  message(FATAL_ERROR "oracolo_check: servono <casi> <gcc> <vcpu_sim> <vx> <vc> <sorgente>")
endif()
list(GET argv 0 casi)
list(GET argv 1 exe_gcc)
list(GET argv 2 vcpu_sim)
list(GET argv 3 vx)
list(GET argv 4 vc)
list(GET argv 5 sorgente)

set(TETTO 16777216)                             # 16 MiB per file
math(EXPR blocchi "${TETTO} / 1024")
find_program(BASH bash REQUIRED)

# Esegue un comando e mette lo stdout in `var`. Si ferma se fallisce o se
# supera il tetto.
function(esegui var chi)
  string(RANDOM LENGTH 12 tag)
  set(f_out "${CMAKE_CURRENT_BINARY_DIR}/oracolo_${tag}.out")
  set(f_err "${CMAKE_CURRENT_BINARY_DIR}/oracolo_${tag}.err")
  execute_process(COMMAND ${BASH} -c "ulimit -f ${blocchi} && exec \"$@\"" oracolo ${ARGN}
                  OUTPUT_FILE ${f_out} ERROR_FILE ${f_err} RESULT_VARIABLE rc)
  file(SIZE ${f_out} n_out)
  if(n_out GREATER_EQUAL TETTO)
    file(REMOVE ${f_out} ${f_err})
    message(FATAL_ERROR "${chi}: l'uscita ha superato il tetto di ${TETTO} byte")
  endif()
  file(READ ${f_out} out)
  file(READ ${f_err} err)
  file(REMOVE ${f_out} ${f_err})
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${chi}: il comando e' fallito (rc=${rc}):\n${out}${err}")
  endif()
  set(${var} "${out}" PARENT_SCOPE)
endfunction()

# I casi, nell'ordine, senza commenti e righe vuote. Un ';' in un commento
# spezzerebbe la riga in due elementi di lista (lo fa anche file(STRINGS)):
# prima si toglie, poi si divide sulle righe. In una chiamata non ce n'e'.
file(READ ${casi} testo_casi)
string(REPLACE ";" "," testo_casi "${testo_casi}")
string(REPLACE "\n" ";" righe "${testo_casi}")
set(chiamate "")
foreach(r ${righe})
  string(REGEX REPLACE "#.*$" "" r "${r}")
  string(STRIP "${r}" r)
  if(NOT r STREQUAL "")
    list(APPEND chiamate "${r}")
  endif()
endforeach()

esegui(out_gcc "gcc" ${exe_gcc})
string(REPLACE "\n" ";" righe_gcc "${out_gcc}")
set(atteso "")
foreach(r ${righe_gcc})
  if(NOT r STREQUAL "")
    list(APPEND atteso "${r}")
  endif()
endforeach()

esegui(out_vc "vcpu_sim" ${vcpu_sim} run ${vx})
string(REPLACE "\n" ";" righe_vc "${out_vc}")
set(ottenuto "")
foreach(r ${righe_vc})
  if(r MATCHES "^r1 = (.+)$")
    list(APPEND ottenuto "${CMAKE_MATCH_1}")
  endif()
endforeach()

# l'interprete dell'IR: se si ferma su un caso, il comando fallisce e il
# messaggio dice dove
esegui(out_ir "vc --esegui-ir" ${vc} ${sorgente} --esegui-ir ${casi})
string(REPLACE "\n" ";" righe_ir "${out_ir}")
set(dall_ir "")
foreach(r ${righe_ir})
  if(NOT r STREQUAL "")
    list(APPEND dall_ir "${r}")
  endif()
endforeach()

list(LENGTH chiamate n)
list(LENGTH atteso n_gcc)
list(LENGTH ottenuto n_vc)
list(LENGTH dall_ir n_ir)
if(NOT n_gcc EQUAL n OR NOT n_vc EQUAL n OR NOT n_ir EQUAL n)
  message(FATAL_ERROR "i casi sono ${n}, gcc ha stampato ${n_gcc} numeri, "
                      "vcpu_sim ${n_vc}, l'IR ${n_ir}\n--- vcpu_sim ---\n${out_vc}")
endif()

set(diversi "")
math(EXPR fine "${n} - 1")
foreach(i RANGE 0 ${fine})
  list(GET chiamate ${i} c)
  list(GET atteso ${i} a)
  list(GET ottenuto ${i} o)
  list(GET dall_ir ${i} r)
  if(a STREQUAL o AND a STREQUAL r)
    continue()
  elseif(r STREQUAL o)
    set(chi "l'abbassamento")
  elseif(a STREQUAL r)
    set(chi "il backend")
  elseif(a STREQUAL o)
    set(chi "l'interprete")
  else()
    set(chi "tutti diversi")
  endif()
  string(APPEND diversi "\n  ${c}: gcc ${a}, IR ${r}, vc ${o}  -> ${chi}")
endforeach()
if(NOT diversi STREQUAL "")
  message(FATAL_ERROR "gcc, l'IR e vc non sono d'accordo:${diversi}")
endif()
message(STATUS "oracolo ok: ${n} casi, gcc, l'IR e vc d'accordo")
