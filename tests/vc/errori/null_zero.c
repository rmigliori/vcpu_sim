/* Un puntatore nullo si scrive NULL, non 0 (MISRA 11.9) (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
boolean f(LINK *p)
{
  return p == 0;
}
