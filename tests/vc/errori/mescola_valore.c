/* Un valore va in una variabile del suo tipo (deciso il 27/12, §3.128;
 * MISRA 10.3): 0 e' sint32, un uint32 si scrive 0u. */
uint32 f(uint32 n)
{
  uint32 u = 0;
  return u;
}
