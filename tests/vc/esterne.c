/* tests/vc/esterne.c — LE CHIAMATE VERSO L'ASSEMBLY (27/12/2026, §3.130).
 *
 * registra e incrementa sono scritte in assembly, in
 * tests/test_vc_esterne.vasm: dopo il loro lavoro sporcano apposta r1..r9,
 * che la convenzione lascia al chiamato. a e b devono sopravvivere. L'oracolo
 * qui non serve: gcc non vede l'assembly. I numeri sono nel chiamante.
 */

void registra(uint32 x);
uint32 incrementa(uint32 x);

uint32 due_volte(uint32 a, uint32 b)
{
  registra(a);
  registra(b);
  uint32 c = incrementa(a);
  (void)incrementa(b);
  registra(c);
  return a + b;
}
