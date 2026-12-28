/* Un array non si assegna (nemmeno in C) (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 a[4];
uint32 b[4];
void f(void)
{
  a = b;
}
