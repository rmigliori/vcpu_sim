# ---------------------------------------------------------------------------
#  vc.cmake — dal sorgente VC all'oggetto (27/12/2026, §3.126).
#
#      vc_object(nome SOURCE x.c)
#
#  vc scrive il .vasm nella cartella di build, e da li' e' un sorgente come gli
#  altri: lo assembla vasm_object, e nome e' un target oggetto che
#  vasm_program accetta in OBJECTS. Il .vasm generato si legge (ogni riga di VC
#  in commento sopra le sue istruzioni): i budget si misurano li'.
# ---------------------------------------------------------------------------

function(vc_object name)
  cmake_parse_arguments(A "" "SOURCE" "" ${ARGN})
  set(vasm ${VASM_BINARY_DIR}/${name}.vasm)
  add_custom_command(
    OUTPUT  ${vasm}
    COMMAND vc ${A_SOURCE} -o ${vasm}
    DEPENDS vc ${A_SOURCE}
    COMMENT "vc   ${name}.vasm"
    VERBATIM)
  vasm_object(${name} SOURCE ${vasm})
endfunction()

# ---------------------------------------------------------------------------
#  L'ORACOLO (27/12/2026, §3.129): gcc sullo stesso sorgente.
#
#      vc_oracolo(nome SOURCE x.c CASI x.casi)
#
#  x.casi ha una chiamata per riga. tools/oracolo.py ne scrive due chiamanti:
#  un main in C, che stampa (long long) di ogni risultato, e un .vasm, che fa
#  dumps r1. Il primo si compila con gcc insieme a x.c, il secondo si linka
#  con x.c compilato da vc; il test oracolo_nome (cmake/oracolo_check.cmake)
#  li esegue tutti e due e confronta i numeri, uno per uno. Il valore atteso
#  lo da' gcc: nessun numero e' scritto a mano. La terza colonna (§3.139) e'
#  l'IR di x.c eseguito da vc --esegui-ir x.casi, senza backend ne' vcpu_sim.
#
#  L'oracolo e' gcc -m32 (docs/proposta-vc.md, sezione 3): i puntatori a 4
#  byte, come VC e la Pico. -fwrapv e -funsigned-char sono la macchina di VC;
#  -O2 fa emergere un comportamento indefinito, se ce ne fosse; -Werror perche'
#  un sorgente VC dev'essere C pulito. I tipi arrivano con -include
#  (src/vc/gcc/vc_tipi.h): il sorgente VC non li nomina.
#
#  Senza -m32 (gcc-multilib) i test ci sono lo stesso, DISABILITATI: ctest li
#  mostra come "Not Run", invece di farli girare con un altro gcc o di
#  tacerli.
# ---------------------------------------------------------------------------

set(VC_TIPI_H ${CMAKE_SOURCE_DIR}/src/vc/gcc/vc_tipi.h)
set(VC_ORACOLO_FLAGS -m32 -std=c11 -O2 -fwrapv -funsigned-char -Wall -Wextra -Werror)

file(WRITE ${CMAKE_BINARY_DIR}/vc_m32.c "#include <stdio.h>\nint main(void) { return printf(\"\"); }\n")
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 ${CMAKE_BINARY_DIR}/vc_m32.c
                        -o ${CMAKE_BINARY_DIR}/vc_m32
                RESULT_VARIABLE _vc_m32_rc OUTPUT_QUIET ERROR_QUIET)
if(_vc_m32_rc EQUAL 0)
  set(VC_ORACOLO ON)
  message(STATUS "vc: l'oracolo c'e' (${CMAKE_C_COMPILER} -m32)")
else()
  set(VC_ORACOLO OFF)
  message(STATUS "vc: ${CMAKE_C_COMPILER} -m32 non linka (gcc-multilib?): "
                 "i test dell'oracolo sono disabilitati")
endif()
file(MAKE_DIRECTORY ${VASM_BINARY_DIR}/oracolo)

function(vc_oracolo name)
  cmake_parse_arguments(A "" "SOURCE;CASI" "" ${ARGN})
  if(NOT VC_ORACOLO)
    add_test(NAME oracolo_${name}
             COMMAND ${CMAKE_COMMAND} -E echo "gcc -m32 non c'e'")
    set_tests_properties(oracolo_${name} PROPERTIES DISABLED TRUE)
    return()
  endif()

  set(dir       ${VASM_BINARY_DIR}/oracolo)
  set(main_c    ${dir}/${name}_main.c)
  set(chiamante ${dir}/${name}_chiamante.vasm)
  set(exe       ${dir}/oracolo_${name}_gcc)

  # I due chiamanti, da un comando solo. Un target suo, da cui dipendono i due
  # che li usano: due target paralleli non devono rifarlo ognuno per se'.
  add_custom_command(
    OUTPUT  ${main_c} ${chiamante}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/oracolo.py
            --vc $<TARGET_FILE:vc> --sorgente ${A_SOURCE} --casi ${A_CASI}
            --main-c ${main_c} --chiamante ${chiamante}
    DEPENDS vc ${A_SOURCE} ${A_CASI} ${CMAKE_SOURCE_DIR}/tools/oracolo.py
    COMMENT "oracolo ${name}: i due chiamanti"
    VERBATIM)
  add_custom_target(oracolo_${name}_casi DEPENDS ${main_c} ${chiamante})

  # vcpu_sim: x.c compilato da vc, col chiamante .vasm
  vc_object(t_oracolo_${name}_vc SOURCE ${A_SOURCE})
  vasm_object(t_oracolo_${name}_main SOURCE ${chiamante})
  add_dependencies(t_oracolo_${name}_main oracolo_${name}_casi)
  vasm_program(oracolo_${name}_vx OBJECTS t_oracolo_${name}_main t_oracolo_${name}_vc)
  get_target_property(vx oracolo_${name}_vx VASM_OUTPUT)

  # gcc: x.c col main in C
  add_custom_command(
    OUTPUT  ${exe}
    COMMAND ${CMAKE_C_COMPILER} ${VC_ORACOLO_FLAGS} -include ${VC_TIPI_H}
            ${A_SOURCE} ${main_c} -o ${exe}
    DEPENDS ${A_SOURCE} ${main_c} ${VC_TIPI_H}
    COMMENT "gcc  oracolo_${name}"
    VERBATIM)
  add_custom_target(oracolo_${name}_gcc ALL DEPENDS ${exe})
  add_dependencies(oracolo_${name}_gcc oracolo_${name}_casi)

  add_test(NAME oracolo_${name}
           COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/oracolo_check.cmake
                   -- ${A_CASI} ${exe} $<TARGET_FILE:vcpu_sim> ${vx}
                      $<TARGET_FILE:vc> ${A_SOURCE})
  set_tests_properties(oracolo_${name} PROPERTIES TIMEOUT ${VASM_TEST_TIMEOUT})
endfunction()
