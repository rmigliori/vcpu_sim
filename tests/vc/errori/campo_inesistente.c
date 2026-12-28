/* Un campo che la struttura non ha (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
LINK *f(LINK *p)
{
  return p->avanti;
}
