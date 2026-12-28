/* Un array extern ha la sua misura (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
extern uint32 a[];
