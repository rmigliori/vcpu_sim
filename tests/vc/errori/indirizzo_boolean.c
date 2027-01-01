/* &b: un boolean in memoria e' un byte, e non c'e' ancora (§3.146). Deve compilare MALE. */
void g(uint32* p);
uint32 f(void)
{
  boolean b = TRUE;
  g(&b);
  return 0u;
}
