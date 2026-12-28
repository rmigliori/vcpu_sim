/* Un indice costante sta sotto la misura dell'array (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 a[8];
uint32 f(void)
{
  return a[8];
}
