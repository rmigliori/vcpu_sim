/* -> vuole un puntatore a una struttura (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
LINK* f(uint32 x)
{
  return x->fwd;
}
