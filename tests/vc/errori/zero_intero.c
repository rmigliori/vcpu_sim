/* { 0 } e' per una struttura: un intero nasce con = 0u (§3.148). Deve compilare MALE. */
uint32 f(void)
{
  uint32 x = { 0 };
  return x;
}
