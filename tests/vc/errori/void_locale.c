/* (void) si scrive su un parametro o su una chiamata: una locale inutilizzata si toglie (§3.148). Deve compilare MALE. */
uint32 f(uint32 a)
{
  uint32 x = a;
  (void)x;
  return a;
}
