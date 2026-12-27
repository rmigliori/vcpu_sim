/* Una chiamata per istruzione (deciso il 27/12, §3.130; MISRA 13.2). */
uint32 g(uint32 x)
{
  return x + 1u;
}

uint32 f(uint32 x)
{
  uint32 y = g(g(x));
  return y;
}
