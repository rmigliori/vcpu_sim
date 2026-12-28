/* tests/vc/strutture.c — LE STRUTTURE E I PUNTATORI (28/12/2026, §3.131).
 *
 * Il sesto passo di vc visto dall'oracolo: una lista intrusiva come quelle
 * del kernel (LINK a offset 0 dentro HEAD e dentro NODO), tutta su globali
 * del file. Le funzioni d'ingresso prendono interi -- un .casi non sa
 * passare un indirizzo -- e restituiscono numeri; i casi sono in
 * strutture.casi, e le globali passano da un caso al successivo nello
 * stesso ordine sui due lati.
 *
 * La disposizione in memoria l'oracolo non la vede: gcc e vc sarebbero
 * d'accordo anche con un offset sbagliato, ognuno coerente con se stesso.
 * La controlla vc_disposizione, col chiamante in assembly.
 */

typedef struct LINK
{
  struct LINK *fwd;
  struct LINK *bwd;
} LINK;

typedef struct HEAD
{
  LINK   pointers;
  uint32 count;
} HEAD;

typedef struct NODO
{
  LINK   pointers;
  sint32 valore;
  uint32 peso;
} NODO;

/* due code una dopo l'altra: seconda.count sta a +20 */
typedef struct DUE
{
  HEAD prima;
  HEAD seconda;
} DUE;

static DUE code;
static NODO n1;
static NODO n2;
static NODO n3;
static LINK *ultimo_tolto;
uint32 contatore;
static uint32 *dove;

void coda_vuota(HEAD *h)
{
  h->pointers.fwd = &h->pointers;
  h->pointers.bwd = &h->pointers;
  h->count = 0u;
}

void in_fondo(HEAD *h, LINK *n)
{
  LINK *ultimo = h->pointers.bwd;
  n->fwd = &h->pointers;
  n->bwd = ultimo;
  ultimo->fwd = n;
  h->pointers.bwd = n;
  h->count = h->count + 1u;
}

LINK *togli_primo(HEAD *h)
{
  LINK *n = h->pointers.fwd;
  if (n == &h->pointers) {
    return NULL;
  }
  LINK *dopo = n->fwd;
  h->pointers.fwd = dopo;
  dopo->bwd = &h->pointers;
  n->fwd = NULL;
  n->bwd = NULL;
  h->count = h->count - 1u;
  return n;
}

sint32 somma(HEAD *h)
{
  sint32 s = 0;
  LINK *n = h->pointers.fwd;
  while (n != &h->pointers) {
    NODO *x = (NODO *)n;
    s = s + x->valore;
    n = n->fwd;
  }
  return s;
}

boolean coerente(HEAD *h)
{
  return h->pointers.fwd->bwd == &h->pointers && h->pointers.bwd->fwd == &h->pointers;
}

void azzera(LINK **pp)
{
  *pp = NULL;
}

/* tre nodi nella seconda coda, coi valori a, b, c: la loro somma */
sint32 lista(sint32 a, sint32 b, sint32 c)
{
  coda_vuota(&code.prima);
  coda_vuota(&code.seconda);
  n1.valore = a;
  n2.valore = b;
  n3.valore = c;
  in_fondo(&code.seconda, &n1.pointers);
  in_fondo(&code.seconda, (LINK *)&n2);
  in_fondo(&code.seconda, &n3.pointers);
  sint32 s = somma(&code.seconda);
  return s;
}

/* la lista (1, 20, 300), e k nodi spostati dalla seconda coda alla prima:
 * la somma della prima meno quella della seconda */
sint32 sposta(uint32 k)
{
  (void)lista(1, 20, 300);
  azzera(&ultimo_tolto);
  uint32 i = 0u;
  while (i < k) {
    ultimo_tolto = togli_primo(&code.seconda);
    if (ultimo_tolto != NULL) {
      in_fondo(&code.prima, ultimo_tolto);
    }
    i = i + 1u;
  }
  sint32 a = somma(&code.prima);
  sint32 b = somma(&code.seconda);
  return a - b;
}

/* dopo sposta: i due conteggi, prima meno seconda (uint32, gira) */
uint32 conteggi(void)
{
  return code.prima.count - code.seconda.count;
}

/* dopo sposta: il valore dell'ultimo nodo tolto, -1 se nessuno */
sint32 tolto(void)
{
  if (ultimo_tolto == NULL) {
    return -1;
  }
  NODO *x = (NODO *)ultimo_tolto;
  return x->valore;
}

/* dopo k spostamenti, le due code sono ancora liste chiuse */
boolean integra(uint32 k)
{
  (void)sposta(k);
  boolean a = coerente(&code.prima);
  boolean b = coerente(&code.seconda);
  return a && b;
}

/* un campo sint32 letto dritto: esteso col segno */
sint32 valore_di(sint32 v)
{
  n1.valore = v;
  NODO *x = &n1;
  return x->valore;
}

/* un campo uint32 letto dritto: esteso con zeri */
uint32 peso(uint32 p)
{
  n3.peso = p;
  NODO *x = &n3;
  return x->peso;
}

boolean pesante(uint32 p)
{
  n2.peso = p;
  NODO *x = &n2;
  return x->peso > 0x7FFFFFFFu;
}

/* un puntatore a uint32: una globale, poi un campo */
uint32 indiretto(uint32 v)
{
  dove = &contatore;
  *dove = v;
  uint32 *q = &n1.peso;
  *q = contatore + 1u;
  return n1.peso;
}
