/* L'indice si usa su un array, non su un puntatore (4.3c) (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 f(uint32* p)
{
  return p[1];
}
