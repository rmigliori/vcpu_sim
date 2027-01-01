/* La copia intera fra due strutture dello stesso tipo, e solo fra loro (§3.146). Deve compilare MALE. */
typedef struct COPPIA
{
  uint32 a;
  uint32 b;
} COPPIA;
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(COPPIA* q, LINK* p)
{
  *q = *p;
}
