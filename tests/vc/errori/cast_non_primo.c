/* Fra puntatori si converte solo una struttura nel suo primo campo (4.3a) (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
typedef struct HEAD
{
  uint32 count;
  LINK   pointers;
} HEAD;
LINK *f(HEAD *h)
{
  return (LINK *)h;
}
