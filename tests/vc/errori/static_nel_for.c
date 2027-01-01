/* Una static si dichiara da sola in un blocco, non nel for (§3.147). Deve compilare MALE. */
uint32 f(void)
{
  uint32 s = 0u;
  for (static uint32 i = 0u; i < 3u; i++)
  {
    s = s + i;
  }
  return s;
}
