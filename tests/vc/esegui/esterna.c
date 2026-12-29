/* tests/vc/esegui/esterna.c — l'interprete si ferma su una chiamata verso
 * l'assembly (§3.139): doppio e' dichiarata e non definita, il corpo e'
 * altrove, e l'interprete non lo ha.
 */

uint32 doppio(uint32 x);

uint32 usa(uint32 x)
{
  uint32 y = doppio(x);
  return y;
}
