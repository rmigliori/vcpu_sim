/* p++ sui puntatori e' rimandato (4.3c) (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(LINK* p)
{
  p++;
}
