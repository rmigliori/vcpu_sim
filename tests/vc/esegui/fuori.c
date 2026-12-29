/* tests/vc/esegui/fuori.c — l'interprete si ferma fuori da un oggetto (§3.139).
 *
 * a[4] su un array di 4: in C un comportamento indefinito (gcc leggerebbe
 * quello che c'e' dopo), e un indice variabile e' di chi scrive (4.8). vc
 * --esegui-ir lo vede: a e' un oggetto di 16 byte, e dopo c'e' un buco.
 */

static uint32 a[4];

uint32 leggi(uint32 i)
{
  return a[i];
}
