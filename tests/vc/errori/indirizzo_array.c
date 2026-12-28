/* &a su un array: si scrive &a[0], o a (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 a[2];
uint32* f(void)
{
  return &a;
}
