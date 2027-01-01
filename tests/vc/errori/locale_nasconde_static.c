/* Una locale non nasconde una static del blocco di fuori (MISRA 5.3, §3.147). Deve compilare MALE. */
uint32 f(uint32 x)
{
  static uint32 n;
  if (x > 0u)
  {
    uint32 n = 1u;
    return n;
  }
  return n;
}
