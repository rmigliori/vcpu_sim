/* Una globale parte a zero; gli inizializzatori vengono dopo (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK *fwd;
} LINK;
uint32 g = 5u;
