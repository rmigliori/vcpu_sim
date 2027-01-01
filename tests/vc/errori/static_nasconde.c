/* Una static non nasconde un nome che si vede, come una locale (MISRA 5.3, §3.147). Deve compilare MALE. */
uint32 f(uint32 n)
{
  static uint32 n;
  return n;
}
