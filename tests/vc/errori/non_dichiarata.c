/* Una funzione si dichiara prima di chiamarla: il C99 non ha dichiarazioni
 * implicite. */
uint32 f(uint32 x)
{
  uint32 y = g(x);
  return y;
}
