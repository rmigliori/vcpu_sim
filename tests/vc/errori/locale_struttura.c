/* Le locali struttura vengono col passo delle locali in memoria (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
extern LINK g;
void f(void)
{
  LINK l = g;
}
