# ---------------------------------------------------------------------------
#  oracolo_check.cmake — l'oracolo: gcc contro vc, un numero alla volta
#  (27/12/2026, §3.129). Invocato da vc_oracolo() in cmake/vc.cmake:
#
#      cmake -P oracolo_check.cmake -- <casi> <eseguibile gcc> <vcpu_sim> <vx>
#
#  L'eseguibile di gcc stampa un numero per riga; vcpu_sim stampa i `dumps`
#  ("r1 = 5"). Le due sequenze devono essere uguali, e lunghe quanto i casi.
#  Se no il messaggio dice QUALE chiamata, con i due valori: il file dei casi
#  serve solo a questo.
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
if(NOT n_argv EQUAL 4)
  message(FATAL_ERROR "oracolo_check: servono <casi> <gcc> <vcpu_sim> <vx>")
endif()
list(GET argv 0 casi)
list(GET argv 1 exe_gcc)
list(GET argv 2 vcpu_sim)
list(GET argv 3 vx)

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

list(LENGTH chiamate n)
list(LENGTH atteso n_gcc)
list(LENGTH ottenuto n_vc)
if(NOT n_gcc EQUAL n OR NOT n_vc EQUAL n)
  message(FATAL_ERROR "i casi sono ${n}, gcc ha stampato ${n_gcc} numeri, "
                      "vcpu_sim ${n_vc}\n--- vcpu_sim ---\n${out_vc}")
endif()

set(diversi "")
math(EXPR fine "${n} - 1")
foreach(i RANGE 0 ${fine})
  list(GET chiamate ${i} c)
  list(GET atteso ${i} a)
  list(GET ottenuto ${i} o)
  if(NOT a STREQUAL o)
    string(APPEND diversi "\n  ${c}: gcc ${a}, vc ${o}")
  endif()
endforeach()
if(NOT diversi STREQUAL "")
  message(FATAL_ERROR "vc e gcc non sono d'accordo:${diversi}")
endif()
message(STATUS "oracolo ok: ${n} casi, vc e gcc d'accordo")
