/* La copia di una struttura intera viene col passo delle locali in memoria (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(LINK* p, LINK* q)
{
  *p = *q;
}
