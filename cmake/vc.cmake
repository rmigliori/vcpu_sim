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
