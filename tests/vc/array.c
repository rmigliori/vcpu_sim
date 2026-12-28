/* tests/vc/array.c — GLI ARRAY E IL FOR (28/12/2026, §3.133).
 *
 * Il settimo passo di vc visto dall'oracolo: array globali di uint32, di
 * sint32, di puntatori e di una struttura come il PCB del kernel (una HEAD
 * annidata, poi un puntatore); l'indice uint32 e sint32, costante e
 * variabile; il for coi suoi tre campi; x++ e x-- su una locale, una
 * globale e un campo; < <= > >= fra puntatori nello stesso array; il nome
 * dell'array che vale &a[0]. La disposizione dell'array la controlla
 * vc_disposizione, col chiamante in assembly.
 */

typedef struct LINK
{
  struct LINK* fwd;
  struct LINK* bwd;
} LINK;

typedef struct HEAD
{
  LINK   pointers;
  uint32 count;
} HEAD;

typedef struct LIVELLO
{
  HEAD  queue;
  LINK* preempted;
} LIVELLO;

static uint32 numeri[10];
static sint32 segni[5];
static LIVELLO livelli[8];
static LIVELLO* scelti[3];
uint32 giri;

void riempi(uint32 base)
{
  for (uint32 i = 0u; i < 10u; i++) {
    numeri[i] = base + i;
  }
}

uint32 primo(uint32* p)
{
  return *p;
}

/* dieci numeri da base in su: la somma (modulo 2^32), piu' il primo letto
 * attraverso il nome dell'array */
uint32 somma_numeri(uint32 base)
{
  riempi(base);
  uint32 s = 0u;
  for (uint32 i = 0u; i < 10u; i++) {
    s = s + numeri[i];
  }
  uint32 p = primo(numeri);
  return s + p;
}

/* all'indietro con x--: ogni numeri[i] - i vale base */
uint32 indietro(uint32 base)
{
  riempi(base);
  uint32 s = 0u;
  uint32 i = 10u;
  while (i != 0u) {
    i--;
    s = s + numeri[i] - i;
  }
  return s;
}

/* un array di sint32 con un indice sint32: v - 1 */
sint32 segni_di(sint32 v)
{
  for (sint32 k = 0; k < 5; k++) {
    segni[k] = v - k;
  }
  sint32 j = 4;
  return segni[j] + segni[0] - segni[j - 1];
}

void livelli_init(void)
{
  for (uint32 i = 0u; i < 8u; i++) {
    livelli[i].queue.pointers.fwd = &livelli[i].queue.pointers;
    livelli[i].queue.pointers.bwd = &livelli[i].queue.pointers;
    livelli[i].queue.count = 0u;
    livelli[i].preempted = NULL;
  }
}

/* sched_ready_above: un livello non vuoto prima di limite */
boolean sopra(LIVELLO* limite)
{
  for (uint32 i = 0u; &livelli[i] < limite; i++) {
    if (livelli[i].queue.count != 0u) {
      return TRUE;
    }
  }
  return FALSE;
}

/* il livello pieno ha un nodo: c'e' qualcuno prima di limite? */
boolean prova_sopra(uint32 pieno, uint32 limite)
{
  livelli_init();
  livelli[pieno].queue.count++;
  boolean r = sopra(&livelli[limite]);
  return r;
}

/* i confronti fra puntatori nello stesso array */
uint32 confronti(uint32 k)
{
  scelti[0] = &livelli[k];
  scelti[1] = livelli;
  scelti[2] = &livelli[7];
  uint32 n = 0u;
  if (scelti[0] >= scelti[1]) {
    n = n + 1u;
  }
  if (scelti[0] <= scelti[2]) {
    n = n + 10u;
  }
  if (scelti[0] > scelti[1]) {
    n = n + 100u;
  }
  if (scelti[2] < scelti[0]) {
    n = n + 1000u;
  }
  return n;
}

/* gli indici costanti, e un puntatore a un elemento: (*p)++ cresce
 * l'elemento (*p++ in C crescerebbe p: vc lo rifiuta) */
uint32 costanti(uint32 v)
{
  numeri[0] = v;
  numeri[9] = v + 1u;
  uint32* p = &numeri[9];
  (*p)++;
  return numeri[9] - numeri[0];
}

/* il for con un assegnamento in testa e in fondo; giri++ su una globale */
uint32 passi(uint32 n)
{
  uint32 i = 0u;
  uint32 c = 0u;
  for (i = 0u; i < n; i = i + 3u) {
    c++;
    giri++;
  }
  return c + i;
}

uint32 quanti_giri(void)
{
  return giri;
}

/* due for di fila con la stessa i: ognuna vive nel suo */
uint32 due_cicli(uint32 n)
{
  uint32 s = 0u;
  for (uint32 i = 0u; i < n; i++) {
    s = s + 1u;
  }
  for (uint32 i = 0u; i < n; i++) {
    s = s + 2u;
  }
  return s;
}
