/* L'assegnamento e' un'istruzione, non un'espressione (deciso il 27/12,
 * §3.127; MISRA 13.4). */
uint32 f(uint32 n)
{
  uint32 x = 0u;
  if (x = n) {
    return 1u;
  }
  return 0u;
}
