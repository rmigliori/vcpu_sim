/* L'indirizzo di una locale viene col passo delle locali in memoria (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void g(uint32* p);
void f(void)
{
  uint32 x = 0u;
  g(&x);
}
