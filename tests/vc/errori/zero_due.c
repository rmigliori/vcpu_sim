/* Un inizializzatore fra graffe diverso da { 0 } aspetta un programma che lo chieda (4.9, §3.148). Deve compilare MALE. */
typedef struct REC
{
  uint32 a;
  uint32 b;
} REC;
uint32 f(void)
{
  REC r = { 0, 0 };
  return r.a;
}
