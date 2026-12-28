/* ---------------------------------------------------------------------------
 *  src/vc/gcc/vc_tipi.h — i tipi di VC visti da gcc (27/12/2026, §3.129).
 *
 *  Per vc uint32, sint32, boolean, TRUE e FALSE sono nomi del linguaggio: li
 *  conosce di suo, e rifiuta int per nome. gcc invece ha bisogno di questo
 *  header, che la build passa con -include: il sorgente VC non lo nomina.
 *  E' "uno per bersaglio, nella lista della macchina" (docs/proposta-vc.md,
 *  sezione 3): questo e' per gcc -m32 sotto Linux, l'oracolo; quello della
 *  Pico arrivera' con la Pico.
 *
 *  I nomi e le misure sono quelli di AUTOSAR (Platform_Types.h): int a 32 bit
 *  sui bersagli di VC, boolean un byte senza segno.
 *
 *  NULL (§3.131) e' l'unica costante puntatore nullo di VC (MISRA 11.9): vc
 *  lo conosce di suo, gcc lo prende da <stddef.h>.
 * --------------------------------------------------------------------------- */
#ifndef VC_TIPI_H
#define VC_TIPI_H

#include <stddef.h>

typedef unsigned int  uint32;
typedef signed int    sint32;
typedef unsigned char boolean;

#define TRUE   ((boolean)1)
#define FALSE  ((boolean)0)

#endif
