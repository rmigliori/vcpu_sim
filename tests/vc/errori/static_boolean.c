/* Una static boolean e' un boolean in memoria, un byte: dopo semaphore, coi tipi stretti (§3.147). Deve compilare MALE. */
boolean f(void)
{
  static boolean fatto;
  return fatto;
}
