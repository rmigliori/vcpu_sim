/* Una struttura non si passa per valore: si passa un puntatore (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
void f(LINK l);
