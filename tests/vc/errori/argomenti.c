/* Il numero degli argomenti e' quello dei parametri. */
uint32 g(uint32 a, uint32 b)
{
  return a + b;
}

uint32 f(uint32 x)
{
  uint32 y = g(x);
  return y;
}
