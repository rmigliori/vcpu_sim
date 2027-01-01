/* tests/vc/locali.c — LE LOCALI IN MEMORIA (01/01/2027, §3.146).
 *
 * Il passo 8a visto dall'oracolo (docs/proposta-vc.md, 4.9): la locale
 * struttura che nasce con una copia, la copia intera, &m, &m.f, &x, &n su
 * un parametro. Le funzioni d'ingresso prendono interi, e le strutture
 * passano per le globali, che vanno da un caso al successivo nello stesso
 * ordine sui tre lati (locali.casi).
 *
 * Nell'IR una locale struttura, e una locale o un parametro di cui si prende
 * l'indirizzo, sono "local": memoria, letta e scritta con load, store e
 * copy. Le altre restano var, in un registro o in una cella.
 */

typedef struct COPPIA
{
  uint32 a;
  uint32 b;
} COPPIA;

typedef struct LINK
{
  struct LINK* fwd;
  struct LINK* bwd;
} LINK;

typedef struct MSG
{
  uint32 tipo;
  sint32 valore;
  uint32 peso;
  uint32 posto;
} MSG;

static COPPIA coppia;
static COPPIA altra;
static LINK pool[4];
static MSG vuoto;
static MSG coda[4];
static uint32 testa;
static uint32 fondo;

/* COPPIA m = *p e' una copia, non un altro nome di *p: con *p = {3, 5},
 * *p diventa {5, 3} e il valore e' 3. Con un puntatore sarebbe {5, 5} e 5. */
uint32 scambia_in(COPPIA* p)
{
  COPPIA m = *p;
  p->a = m.b;
  p->b = m.a;
  return m.a;
}

uint32 scambia(uint32 a, uint32 b)
{
  coppia.a = a;
  coppia.b = b;
  uint32 r = scambia_in(&coppia);
  return r;
}

uint32 leggi_a(void)
{
  return coppia.a;
}

uint32 leggi_b(void)
{
  return coppia.b;
}

/* la copia intera: da una globale a una locale, e da li' a un'altra globale;
 * coppia non cambia */
uint32 salva(uint32 nuovo)
{
  COPPIA m = coppia;
  m.a = nuovo;
  altra = m;
  return altra.a + altra.b - coppia.a;
}

/* una locale struttura assegnata dopo la nascita */
uint32 riprendi(void)
{
  COPPIA m = coppia;
  m = altra;
  return m.a;
}

/* due locali m in due blocchi fratelli: nell'IR m e m.2 */
uint32 fratelli(uint32 x)
{
  uint32 r = 0u;
  if (x > 0u)
  {
    COPPIA m = coppia;
    r = m.a;
  }
  else
  {
    COPPIA m = altra;
    r = m.b;
  }
  return r;
}

/* la forma di buf_alloc e di tmgr_drain (timeout_manager.vasm:135): l'esito
 * come valore, il blocco attraverso un puntatore (4.1, T**) */
uint32 prendi(uint32 n, LINK** out)
{
  if (n >= 4u)
  {
    *out = NULL;
    return 1u;
  }
  *out = &pool[n];
  return 0u;
}

uint32 preleva(uint32 n)
{
  LINK* b = NULL;
  uint32 e = prendi(n, &b);
  if (b == NULL)
  {
    return e + 100u;
  }
  if (b != &pool[n])
  {
    return 200u;
  }
  b->fwd = b;
  return e;
}

/* & su un parametro: tetto() cambia n da dove sta */
void tetto(uint32* v, uint32 max)
{
  if (*v > max)
  {
    *v = max;
  }
}

uint32 misura(uint32 n)
{
  tetto(&n, 100u);
  return n + 1u;
}

/* &m.f: l'indirizzo di un campo di una locale */
uint32 campo(uint32 x)
{
  COPPIA m = coppia;
  tetto(&m.b, x);
  return m.b;
}

/* &k in un ciclo: ogni giro passa da conta(), e k si rilegge dalla memoria */
void conta(uint32* c)
{
  *c = *c + 1u;
}

uint32 conteggio(uint32 n)
{
  uint32 k = 0u;
  uint32 i = 0u;
  for (i = 0u; i < n; i++)
  {
    conta(&k);
  }
  return k;
}

/* l'anello della 4.9: la copia intera dentro e fuori da un array. metti()
 * restituisce il posto dopo, perche' i casi chiamano solo funzioni con un
 * valore */
uint32 metti(sint32 valore, uint32 peso)
{
  MSG m = vuoto;
  m.tipo = 1u;
  m.valore = valore;
  m.peso = peso;
  m.posto = fondo;
  coda[fondo] = m;
  fondo++;
  if (fondo == 4u)
  {
    fondo = 0u;
  }
  return fondo;
}

sint32 togli(void)
{
  MSG m = coda[testa];
  coda[testa] = vuoto;
  testa++;
  if (testa == 4u)
  {
    testa = 0u;
  }
  return m.valore;
}

uint32 pesa(void)
{
  uint32 s = 0u;
  uint32 i = 0u;
  for (i = 0u; i < 4u; i++)
  {
    MSG m = coda[i];
    s = s + m.peso + m.posto;
  }
  return s;
}
