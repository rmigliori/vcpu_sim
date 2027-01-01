/* Due tipi del blocco con lo stesso nome in due funzioni: un nome di tipo e' unico nel file (MISRA 5.6, 5.7; §3.148). Deve compilare MALE. */
uint32 f(void)
{
  typedef struct REC
  {
    uint32 a;
  } REC;
  REC r = { 0 };
  return r.a;
}
uint32 g(void)
{
  typedef struct REC
  {
    uint32 b;
  } REC;
  REC r = { 0 };
  return r.b;
}
