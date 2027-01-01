/* Una locale struttura nasce con la copia di una struttura dello stesso tipo (§3.146). Deve compilare MALE. */
typedef struct COPPIA
{
  uint32 a;
  uint32 b;
} COPPIA;
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
uint32 f(LINK* p)
{
  COPPIA m = *p;
  return m.a;
}
