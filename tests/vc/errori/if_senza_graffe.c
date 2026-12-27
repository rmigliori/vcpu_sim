/* Le graffe sono obbligatorie (deciso il 27/12, §3.127; MISRA 15.6). */
uint32 f(uint32 n)
{
  if (n > 1u)
    return 1u;
  return 0u;
}
