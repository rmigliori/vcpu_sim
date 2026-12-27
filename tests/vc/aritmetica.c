/* tests/vc/aritmetica.c — IL PRIMO PROGRAMMA VC (27/12/2026, §3.126).
 *
 * Il primo passo di vc (docs/proposta-vc.md): funzioni foglia, parametri
 * uint32, un corpo di soli return, costanti col suffisso u, + e -. Lo chiama
 * tests/test_vc_aritmetica.vasm, dove stanno i numeri.
 *
 * Ancora niente #include: uint32 e' un nome che vc conosce di suo, e gcc
 * questo file non lo compila (l'header dei typedef arriva con l'oracolo).
 */

uint32 piu_uno(uint32 a)
{
  return a + 1u;
}

uint32 differenza(uint32 a, uint32 b)
{
  return a - b;
}
