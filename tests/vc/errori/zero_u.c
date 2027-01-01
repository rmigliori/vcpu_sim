/* { 0 } si scrive cosi': la forma del C per "tutto a zero" (§3.148). Deve compilare MALE. */
typedef struct REC
{
  uint32 a;
} REC;
uint32 f(void)
{
  REC r = { 0u };
  return r.a;
}
