/* Una locale struttura nasce con un valore, come ogni locale (MISRA 9.1); { 0 } viene con l'8c (§3.146). Deve compilare MALE. */
typedef struct COPPIA
{
  uint32 a;
  uint32 b;
} COPPIA;
uint32 f(void)
{
  COPPIA m;
  return 0u;
}
