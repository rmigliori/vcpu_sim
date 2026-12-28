/* < fra due puntatori viene con gli array (MISRA 18.3) (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
boolean f(LINK *p, LINK *q)
{
  return p < q;
}
