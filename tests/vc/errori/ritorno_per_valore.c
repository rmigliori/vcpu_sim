/* Una struttura non si restituisce per valore (28/12/2026, §3.131). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
LINK f(void);
