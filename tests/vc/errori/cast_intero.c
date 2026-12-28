/* Un puntatore non diventa un numero (MISRA 11.4) (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 f(LINK* p)
{
  return (uint32)p;
}
