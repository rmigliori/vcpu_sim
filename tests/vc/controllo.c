/* tests/vc/controllo.c — IL CORPO DI UNA FUNZIONE (27/12/2026, §3.127).
 *
 * Il secondo passo di vc: le locali, l'assegnamento, if/else, while, il
 * return anticipato, i confronti, && || ! e boolean. Lo chiama
 * tests/test_vc_controllo.vasm, dove stanno i numeri.
 */

/* Euclide per sottrazioni */
uint32 mcd(uint32 a, uint32 b)
{
  uint32 x = a;
  uint32 y = b;
  while (x != y) {
    if (x > y) {
      x = x - y;
    } else {
      y = y - x;
    }
  }
  return x;
}

boolean dentro(uint32 v, uint32 lo, uint32 hi)
{
  return (v >= lo) && (v <= hi);
}

/* un ciclo limitato da un contatore, come le scansioni del kernel */
uint32 primo_sopra(uint32 n, uint32 soglia)
{
  uint32 i = 0u;
  while (i != n) {
    if (i > soglia) {
      return i;
    }
    i = i + 1u;
  }
  return n;
}
