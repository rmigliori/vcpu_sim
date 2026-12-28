/* La condizione dev'essere boolean, anche con un puntatore (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
uint32 f(LINK *p)
{
  if (p) {
    return 1u;
  }
  return 0u;
}
