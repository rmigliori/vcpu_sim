/* Un array in una struttura: non ancora in vc (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
typedef struct S
{
  uint32 v[4];
} S;
