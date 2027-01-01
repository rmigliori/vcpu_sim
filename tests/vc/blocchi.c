/* tests/vc/blocchi.c — IL TIPO NEL BLOCCO, { 0 }, MISRA 2.7 (01/01/2027, §3.148).
 *
 * Il passo 8c visto dall'oracolo (docs/proposta-vc.md, 4.9):
 *
 *   il tipo nel blocco  typedef struct ... in un corpo: il nome vale fino
 *                       alla '}' del blocco, ed e' unico nel file (MISRA
 *                       5.6, 5.7). L'incapsulamento dell'utente: la
 *                       struttura con cui leggi() vede un record e' sua
 *   { 0 }               la terza nascita di una locale struttura: tutto
 *                       l'oggetto a zero, i puntatori NULL. Nell'IR zero
 *                       [a], n; rinasce a ogni passaggio (prova(3) = 3)
 *   (void)p             un parametro inutilizzato apposta (MISRA 2.7):
 *                       senza, vc si ferma
 */

typedef struct LINK
{
  struct LINK* fwd;
  struct LINK* bwd;
} LINK;

typedef struct MSG
{
  uint32 tipo;
  sint32 valore;
  LINK*  link;
  uint32 peso;
} MSG;

static uint32 righe[8];

/* i record in parole: chiave e valore del record i */
uint32 carica(uint32 i, uint32 chiave, uint32 valore)
{
  righe[i + i] = chiave;
  righe[i + i + 1u] = valore;
  return i;
}

/* l'incapsulamento (4.9): REC e' un dettaglio di leggi(), che restituisce
 * solo cio' che ne ricava */
uint32 leggi(uint32 i)
{
  typedef struct REC
  {
    uint32 chiave;
    uint32 valore;
  } REC;
  REC r = { 0 };
  r.chiave = righe[i + i];
  r.valore = righe[i + i + 1u];
  return r.chiave + r.valore;
}

/* { 0 } rinasce a ogni giro: prova(3) = 3, non 6 */
uint32 prova(uint32 n)
{
  uint32 s = 0u;
  uint32 i = 0u;
  for (i = 0u; i < n; i++)
  {
    MSG m = { 0 };
    m.peso++;
    s = s + m.peso;
  }
  return s;
}

/* { 0 } mette a NULL i puntatori, e a zero il resto: nulli() = 4 */
uint32 nulli(void)
{
  LINK l = { 0 };
  MSG m = { 0 };
  uint32 r = 0u;
  if (l.fwd == NULL)
  {
    r++;
  }
  if (l.bwd == NULL)
  {
    r++;
  }
  if (m.link == NULL)
  {
    r++;
  }
  if (m.valore == 0)
  {
    r++;
  }
  return r;
}

/* una static del tipo del blocco */
uint32 conta_chiave(uint32 chiave)
{
  typedef struct CONTO
  {
    uint32 chiave;
    uint32 volte;
  } CONTO;
  static CONTO ultimo;
  if (ultimo.chiave != chiave)
  {
    ultimo.chiave = chiave;
    ultimo.volte = 0u;
  }
  ultimo.volte++;
  return ultimo.volte;
}

/* un tipo nel blocco di un if: vale fino alla sua '}' */
uint32 dentro(uint32 x)
{
  uint32 r = 0u;
  if (x > 0u)
  {
    typedef struct COPPIA
    {
      uint32 a;
      uint32 b;
    } COPPIA;
    COPPIA c = { 0 };
    c.a = x;
    c.b = x + 1u;
    r = c.a + c.b;
  }
  return r;
}

/* un tipo del blocco che punta a se stesso */
uint32 catena(void)
{
  typedef struct ANELLO
  {
    struct ANELLO* prossimo;
    uint32         valore;
  } ANELLO;
  ANELLO a = { 0 };
  ANELLO b = { 0 };
  a.prossimo = &b;
  a.valore = 1u;
  b.prossimo = &a;
  b.valore = 2u;
  ANELLO* p = a.prossimo;
  ANELLO* q = p->prossimo;
  return p->valore + q->valore;
}

/* { 0 }, poi la copia: tutti i byte sono scritti */
uint32 copia_zero(uint32 v)
{
  MSG m = { 0 };
  m.peso = v;
  MSG n = m;
  return n.peso + n.tipo;
}

/* una firma imposta: dato non serve, e lo si dice (MISRA 2.7) */
uint32 gestore(uint32 evento, uint32 dato)
{
  (void)dato;
  return evento + 1u;
}
