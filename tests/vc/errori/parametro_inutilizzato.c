/* Un parametro inutilizzato (MISRA 2.7, §3.148): se lo e' apposta, (void)p;. Deve compilare MALE. */
uint32 f(uint32 a,
         uint32 b)
{
  return a;
}
