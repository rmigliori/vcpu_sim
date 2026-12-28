/* L'aritmetica dei puntatori non e' VC (4.3c, MISRA 18.4) (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
LINK *f(LINK *p)
{
  return p + 1u;
}
