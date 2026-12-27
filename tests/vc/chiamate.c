/* tests/vc/chiamate.c — LE CHIAMATE (27/12/2026, §3.130).
 *
 * Il quinto passo di vc: funzioni VC che chiamano funzioni VC. Le variabili
 * di una funzione che chiama vivono in r10..r13 e poi nelle celle del frame;
 * r1..r9 li sporca il chiamato. Niente numeri scritti a mano: lo controlla
 * l'oracolo, coi casi di chiamate.casi.
 */

uint32 quadrato_per_somme(uint32 n);     /* dichiarata qui, definita in fondo */

/* una foglia che non e' commutativa: un argomento scambiato si vede */
uint32 combina(uint32 a, uint32 b, uint32 c)
{
  return a - b + c + c;
}

/* x sopravvive a due chiamate */
uint32 triplo(uint32 x)
{
  uint32 doppio = combina(x, x, x);
  uint32 t = combina(doppio, 0u, 0u);
  return t + x;
}

uint32 somma_quadrati(uint32 a, uint32 b)
{
  uint32 qa = quadrato_per_somme(a);
  uint32 qb = quadrato_per_somme(b);
  return qa + qb;
}

/* sette variabili vive attraverso le chiamate: tre stanno nelle celle */
uint32 sei(uint32 a, uint32 b, uint32 c, uint32 d)
{
  uint32 e = combina(a, b, c);
  uint32 f = combina(d, c, b);
  uint32 g = combina(e, f, a);
  return a - b + c - d + e - f + g;
}

boolean minore(sint32 a, sint32 b)
{
  return a < b;
}

/* la chiamata come condizione */
sint32 conta(sint32 da, sint32 a)
{
  sint32 n = 0;
  while (minore(da, a)) {
    da = da + 1;
    n = n + 1;
  }
  return n;
}

sint32 assoluto(sint32 x)
{
  if (minore(x, 0)) {
    return -x;
  }
  return x;
}

void niente(void)
{
  return;
}

uint32 dopo_niente(uint32 x)
{
  niente();
  return x;
}

uint32 scarta(uint32 x)
{
  (void)combina(x, 1u, 2u);
  return x;
}

uint32 quadrato_per_somme(uint32 n)
{
  uint32 acc = 0u;
  uint32 i = 0u;
  while (i != n) {
    acc = combina(acc, n, n);
    i = i + 1u;
  }
  return acc;
}
