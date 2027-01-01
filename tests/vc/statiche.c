/* tests/vc/statiche.c — LA LOCALE STATIC (01/01/2027, §3.147).
 *
 * Il passo 8b visto dall'oracolo (docs/proposta-vc.md, 4.9): static T x;
 * in un corpo. Il nome vale nel blocco, la memoria e' quella di una globale:
 * parte a zero una volta, al caricamento, e resta fra una chiamata e
 * l'altra. Nell'IR e' "global f.x: 4 byte, static", nel .vasm _S1, _S2...
 * senza .global.
 *
 * Il contrasto con una locale (8a): quella nasce a ogni chiamata e muore
 * al ret, e il suo indirizzo non si restituisce (gcc -Werror lo ferma);
 * quello di una static si', come in cella().
 */

typedef struct MSG
{
  uint32 tipo;
  uint32 valore;
} MSG;

static MSG fonte;

/* 1, 2, 3...: n resta fra una chiamata e l'altra */
uint32 prossimo(void)
{
  static uint32 n;
  n++;
  return n;
}

/* un'altra n, un'altra globale: altro.n, non prossimo.n */
uint32 altro(void)
{
  static uint32 n;
  n = n + 10u;
  return n;
}

/* l'indirizzo di una static vale anche dopo il return */
uint32* cella(void)
{
  static uint32 c;
  return &c;
}

uint32 aggiungi(uint32 v)
{
  uint32* p = cella();
  *p = *p + v;
  uint32* q = cella();
  return *q;
}

/* volte parte da zero una volta sola; qui rinasce a ogni giro. giri(3) =
 * (1+1) + (2+1) + (3+1) = 9, poi giri(2) = (4+1) + (5+1) = 11 */
uint32 giri(uint32 n)
{
  uint32 s = 0u;
  uint32 i = 0u;
  for (i = 0u; i < n; i++)
  {
    static uint32 volte;
    uint32 qui = 0u;
    volte++;
    qui++;
    s = s + volte + qui;
  }
  return s;
}

/* una static struttura, riempita con la copia intera (8a) */
uint32 ricorda(uint32 v)
{
  static MSG ultimo;
  uint32 prima = ultimo.valore;
  fonte.tipo = 1u;
  fonte.valore = v;
  ultimo = fonte;
  return prima;
}

/* un array static: gli ultimi quattro valori */
uint32 storia_di(uint32 v)
{
  static uint32 storia[4];
  static uint32 dove;
  storia[dove] = v;
  dove++;
  if (dove == 4u)
  {
    dove = 0u;
  }
  return storia[0] + storia[1] + storia[2] + storia[3];
}

/* due static n in due blocchi fratelli: fratelli.n e fratelli.n.2 */
uint32 fratelli(uint32 x)
{
  uint32 r = 0u;
  if (x > 0u)
  {
    static uint32 n;
    n++;
    r = n;
  }
  else
  {
    static uint32 n;
    n = n + 100u;
    r = n;
  }
  return r;
}
