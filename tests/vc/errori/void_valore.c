/* Una funzione void non ha un valore. */
void niente(void)
{
  return;
}

uint32 f(uint32 x)
{
  uint32 y = niente();
  return x;
}
