# ---------------------------------------------------------------------------
#  vc_giro.cmake — il giro del lettore dell'IR (01/01/2027, §3.140). Invocato
#  dai test vc_giro_* in CMakeLists.txt:
#
#      cmake -P vc_giro.cmake -- <vc> <sorgente.c> <cartella>
#
#  Due passaggi di vc:
#
#      vc x.c   -o a.vasm --emit-ir a.ir     l'IR scritto dall'abbassamento
#      vc a.ir  -o b.vasm --emit-ir b.ir     lo stesso IR, riletto dal testo
#
#  Il lettore e' giusto se a.ir e b.ir sono lo stesso testo, e a.vasm e b.vasm
#  lo stesso programma. Si tolgono le righe di commento: la prima dell'IR
#  nomina il file d'origine, e quelle del .vasm citano la riga del sorgente,
#  del .c nel primo e del .ir nel secondo.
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
if(NOT n_argv EQUAL 3)
  message(FATAL_ERROR "vc_giro: servono <vc> <sorgente.c> <cartella>")
endif()
list(GET argv 0 vc)
list(GET argv 1 sorgente)
list(GET argv 2 dir)
file(MAKE_DIRECTORY "${dir}")

function(vc_run)
  execute_process(COMMAND "${vc}" ${ARGN}
                  RESULT_VARIABLE rc ERROR_VARIABLE err OUTPUT_QUIET)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "vc ${ARGN}: rc ${rc}\n${err}")
  endif()
endfunction()

vc_run("${sorgente}" -o "${dir}/a.vasm" --emit-ir "${dir}/a.ir")
vc_run("${dir}/a.ir" -o "${dir}/b.vasm" --emit-ir "${dir}/b.ir")

# Il file senza le righe di commento, in <file>.senza: su quello il diff.
function(senza_commenti file)
  file(READ "${file}" t)
  set(t "\n${t}")
  string(REGEX REPLACE "\n;[^\n]*" "" t "${t}")
  file(WRITE "${file}.senza" "${t}")
endfunction()

foreach(coppia "a.ir;b.ir" "a.vasm;b.vasm")
  list(GET coppia 0 x)
  list(GET coppia 1 y)
  senza_commenti("${dir}/${x}")
  senza_commenti("${dir}/${y}")
  execute_process(COMMAND diff -u "${dir}/${x}.senza" "${dir}/${y}.senza"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "vc_giro: ${x} e ${y} diversi (${sorgente})\n${out}")
  endif()
endforeach()
message("vc_giro: ${sorgente}: lo stesso IR e lo stesso .vasm")
