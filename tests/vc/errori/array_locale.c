/* Gli array locali vengono col passo delle locali in memoria (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(void)
{
  uint32 a[4];
}
