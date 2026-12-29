/* tests/vc/esegui/tetto.c — l'interprete si ferma dopo il tetto (§3.139): un
 * ciclo che non finisce non tiene fermo ctest.
 */

uint32 gira(uint32 x)
{
  uint32 n = x;
  while (TRUE)
  {
    n++;
  }
  return n;
}
