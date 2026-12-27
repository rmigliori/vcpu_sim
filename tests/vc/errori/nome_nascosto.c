/* Una locale non nasconde un nome visibile (deciso il 27/12, §3.127; MISRA 5.3). */
uint32 f(uint32 n)
{
  uint32 x = n;
  if (n > 1u) {
    uint32 x = 2u;
    return x;
  }
  return x;
}
