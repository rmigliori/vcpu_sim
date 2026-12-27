/* Una funzione non void non arriva in fondo senza return (C11 6.9.1). */
uint32 f(uint32 n)
{
  if (n > 1u) {
    return 1u;
  }
}
