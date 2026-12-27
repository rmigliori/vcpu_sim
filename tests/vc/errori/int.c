/* tests/vc/errori/int.c — int non e' un tipo di VC (27/12/2026, §3.126).
 * I tipi hanno i nomi di AUTOSAR (docs/proposta-vc.md, sezione 3): int,
 * long, short, unsigned, signed sono rifiutati per nome. Deve compilare MALE.
 */
int piu_uno(int a)
{
  return a + 1u;
}
