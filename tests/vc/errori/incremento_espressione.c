/* x++ sta da solo, come istruzione (MISRA 13.3) (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 f(uint32 x)
{
  uint32 y = x++;
  return y;
}
