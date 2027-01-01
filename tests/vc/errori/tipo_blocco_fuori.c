/* Un tipo del blocco vale fino alla '}' del suo blocco (§3.148). Deve compilare MALE. */
uint32 f(uint32 x)
{
  if (x > 0u)
  {
    typedef struct REC
    {
      uint32 a;
    } REC;
    REC r = { 0 };
    x = r.a;
  }
  REC s = { 0 };
  return s.a + x;
}
