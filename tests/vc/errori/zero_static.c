/* Una static parte gia' da zero: { 0 } direbbe cio' che succede da se' (§3.148). Deve compilare MALE. */
typedef struct REC
{
  uint32 a;
} REC;
uint32 f(void)
{
  static REC r = { 0 };
  return r.a;
}
