/* tests/vc/disposizione.c — LA DISPOSIZIONE IN MEMORIA (28/12/2026, §3.131).
 *
 * Le strutture del kernel scritte in VC, lette e scritte da un chiamante in
 * assembly che include i VERI tcb.vinc e semaphore.vinc: se vc mette un
 * campo a un offset diverso da quello dell'assemblatore, i numeri cambiano.
 * L'oracolo questo non lo vede: gcc e vc sbaglierebbero d'accordo, ognuno
 * coerente con se stesso. I numeri sono nel chiamante,
 * tests/test_vc_disposizione.vasm.
 *
 * current e' una globale dell'assembly (extern); chiamate e' di VC, e
 * l'assembly la legge. livelli (§3.133) sono otto PCB contigui riservati
 * dall'assembly con .res PCB, come pcb0..pcb7 nel kernel: VC li vede come un
 * array.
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

typedef struct TCB
{
  LINK        pointers;
  uint32      sp;
  struct PCB* pcb;
  uint32      state;
  uint32      crit;
  uint32      nopreempt;
} TCB;

typedef struct PCB
{
  HEAD queue;
  TCB* preempted;
} PCB;

typedef struct SEMAPHORE
{
  LINK   pointers;
  sint32 resources;
} SEMAPHORE;

extern TCB* current;
uint32 chiamate;
extern PCB livelli[8];

uint32 stato(TCB* t)
{
  return t->state;
}

PCB* livello(TCB* t)
{
  return t->pcb;
}

uint32 in_coda(PCB* p)
{
  return p->queue.count;
}

TCB* interrotto(PCB* p)
{
  return p->preempted;
}

TCB* primo(PCB* p)
{
  LINK* n = p->queue.pointers.fwd;
  return (TCB*)n;
}

uint32 crit_corrente(void)
{
  chiamate = chiamate + 1u;
  return current->crit;
}

sint32 risorse(SEMAPHORE* s)
{
  return s->resources;
}

void paga(SEMAPHORE* s)
{
  s->resources = s->resources - 1;
}

void metti_nopreempt(TCB* t, uint32 v)
{
  t->nopreempt = v;
}

uint32* dove_sp(TCB* t)
{
  return &t->sp;
}

PCB* livello_n(uint32 i)
{
  return &livelli[i];
}

uint32 in_coda_n(uint32 i)
{
  return livelli[i].queue.count;
}

boolean pronti_sopra(PCB* limite)
{
  for (uint32 i = 0u; &livelli[i] < limite; i++) {
    if (livelli[i].queue.count != 0u) {
      return TRUE;
    }
  }
  return FALSE;
}
