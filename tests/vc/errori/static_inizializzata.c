/* Una static parte da zero, come una globale: l'inizializzatore non c'e' ancora (§3.147). Deve compilare MALE. */
uint32 f(void)
{
  static uint32 n = 5u;
  n++;
  return n;
}
