/* *p++ in C e' *(p++): vc lo rifiuta invece di leggerlo (*p)++ (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(uint32* p)
{
  *p++;
}
