/* Il risultato non si ignora: (void) se e' voluto (deciso il 27/12, §3.130;
 * MISRA 17.7). */
uint32 g(uint32 x)
{
  return x + 1u;
}

uint32 f(uint32 x)
{
  g(x);
  return x;
}
