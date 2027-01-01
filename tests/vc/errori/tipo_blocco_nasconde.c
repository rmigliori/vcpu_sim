/* Un tipo del blocco ha un nome unico nel file, anche rispetto ai tipi del file (MISRA 5.6, 5.7; §3.148). Deve compilare MALE. */
typedef struct REC
{
  uint32 a;
} REC;
uint32 f(void)
{
  typedef struct REC
  {
    uint32 b;
  } REC;
  REC r = { 0 };
  return r.b;
}
