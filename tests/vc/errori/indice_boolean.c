/* Un indice e' uint32 o sint32 (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 a[2];
uint32 f(boolean b)
{
  return a[b];
}
