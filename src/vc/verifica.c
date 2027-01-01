// ---------------------------------------------------------------------------
//  verifica.c — il verificatore dell'IR (29/12/2026, §3.139).
//
//  Sempre acceso, dopo l'abbassamento e prima della stampa e del backend
//  (docs/proposta-vc.md, sezione 8). Un IR malformato e' un errore di vc, non
//  di chi scrive: si ferma con "file:riga: verificatore: ...", la riga di VC
//  da cui viene l'istruzione. Dal §3.140 anche dopo il lettore, su un IR
//  scritto a mano: li' la riga e' quella del .ir, e i casi negativi sono in
//  tests/vc/ir/errori.
//
//  I TIPI. Per ogni istruzione si ricalcola il tipo del risultato con le
//  regole dell'IR esatto, e deve essere quello che l'abbassamento ha scritto:
//
//      add      due interi dello stesso tipo a n bit -> n+1 bit; un ptr piu'
//               un intero -> ptr
//      sub      due interi dello stesso tipo -> s(n+1): la differenza ha
//               sempre il segno
//      mul      due interi dello stesso tipo -> 2n bit
//      wrap.T   un intero -> T, u32 o s32
//      set, if  due valori del tipo cty; < <= > >= non su un bool; mai due
//               costanti, che l'abbassamento calcola (§3.140)
//      load.T   da un ptr; store.T scrive un T. T e' u32, s32 o ptr
//      call     gli argomenti coi tipi dei parametri; ret il tipo restituito
//      addrlocal  -> ptr (§3.145); copy fra due ptr, un multiplo di 4 byte;
//               zero a un ptr, un multiplo di 4 byte (§3.148).
//               Una variabile in memoria (un parametro "local", §3.146) non
//               compare come valore
//
//  Una costante prende il tipo dell'altro operando, o della destinazione, e
//  ci deve stare (un ptr costante e' solo 0, NULL).
//
//  I TEMPORANEI. Ognuno ha un tipo solo, e si legge solo dove e' scritto su
//  ogni cammino che arriva li'. Non vive attraverso una call, ne' attraverso
//  un'etichetta raggiunta da un salto all'indietro (lower.c: un temporaneo
//  vive dentro un'istruzione di VC). Oggi i salti dei temporanei vanno solo
//  in avanti, quindi basta scorrere le righe: l'insieme dei temporanei
//  scritti a un'etichetta e' l'intersezione di quelli dei salti che ci
//  arrivano, e della riga prima se ci si cade dentro.
//
//  LE ETICHETTE. Ogni salto ha la sua, nella stessa funzione, scritta una
//  volta; una funzione non cade oltre la sua ultima riga.
//
//  IL FORALL (§3.142, §3.143; docs/proposta-vc.md, sezione 8, "Le regole
//  della regione"). Ogni forall ha il suo endforall, fino a VC_FORALL_LIVELLI
//  uno dentro l'altro. L'indice e' u32 o s32; gli estremi sono variabili o
//  costanti del suo tipo. Nessun salto entra nel corpo o ne esce, e nel corpo
//  non c'e' ret. LE VARIABILI DEL GIRO (l'indice e le var in testa al corpo,
//  IrFunc.vscope) si vedono solo nel corpo del loro forall; nel corpo si
//  scrivono solo quelle del suo giro (quelle della funzione e di un giro
//  esterno sono condivise fra i giri), e si leggono solo dopo essere state
//  scritte nello stesso giro su ogni cammino: l'indice e' scritto dal forall.
//  Nessun temporaneo passa il bordo: al forall e all'endforall l'insieme dei
//  temporanei scritti si svuota. I temporanei e le variabili del giro stanno
//  nello stesso insieme; un salto all'indietro dentro il corpo svuota i
//  primi, non le seconde, che hanno una casa fissa.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

#define MAX_TEMPS   4096        // per funzione
#define MAX_PENDING 64          // etichette con un salto in avanti in sospeso
#define VAR_BIT(n)  (MAX_TEMPS + 1 + (n))    // una variabile del giro nell'insieme
#define WORDS       ((MAX_TEMPS + 1 + VC_MAX_VARS) / 64 + 1)

typedef struct
{
  uint64_t w[WORDS];
} Set;

static int  g_label_pos[VC_MAX_IR + 1];     // la riga dell'etichetta, -1 se non c'e'
static const IrFunc* g_label_func[VC_MAX_IR + 1];   // la funzione che la scrive
static int  g_backward[VC_MAX_IR + 1];      // raggiunta da un salto all'indietro
static int  g_slot[VC_MAX_IR + 1];          // il suo insieme in sospeso, -1 se no
static Set  g_pending[MAX_PENDING];
static int  g_pending_used[MAX_PENDING];
static IrType g_ttype[MAX_TEMPS + 1];
static int  g_region[VC_MAX_IR];            // il forall del corpo dove sta la riga, -1 fuori

static void set_all(Set* s)          { memset(s->w, 0xFF, sizeof s->w); }
static void set_none(Set* s)         { memset(s->w, 0, sizeof s->w); }
static void set_add(Set* s, int t)   { s->w[t / 64] |= (uint64_t)1 << (t % 64); }
static int  set_has(const Set* s, int t) { return (s->w[t / 64] >> (t % 64)) & 1; }
static void set_and(Set* s, const Set* o)
{
  for (int i = 0; i < WORDS; ++i) s->w[i] &= o->w[i];
}
static void set_del(Set* s, int t)   { s->w[t / 64] &= ~((uint64_t)1 << (t % 64)); }
// I temporanei fuori dall'insieme, le variabili del giro restano.
static void set_no_temps(Set* s)
{
  for (int t = 0; t <= MAX_TEMPS; ++t) set_del(s, t);
}

static int same(IrType a, IrType b)
{
  return a.kind == b.kind && (a.kind != IK_U && a.kind != IK_S ? 1 : a.bits == b.bits);
}

static int is_int(IrType t)
{
  return t.kind == IK_U || t.kind == IK_S;
}

typedef struct
{
  const IrUnit* ir;
  const IrFunc* f;
  const IrOp*   o;
} Ver;

static int fail(const Ver* v, const char* what)
{
  char text[256];
  vc_ir_op_text(v->ir, v->f, v->o, text, sizeof text);
  return vc_fail(v->o->line, "verificatore: in %s, '%s': %s", v->f->name, text, what);
}

// Il tipo di un valore; IK_NONE per una costante, che non ne ha uno suo.
static IrType type_of(const Ver* v, Val x)
{
  IrType none = { IK_NONE, 0 };
  if (x.kind == VA_TEMP) return g_ttype[x.n];
  if (x.kind == VA_VAR)  return v->f->vty[x.n];
  return none;
}

// x deve essere di tipo t: un valore di quel tipo, o una costante che ci sta.
static int want(const Ver* v, Val x, IrType t, const char* chi)
{
  char msg[128];
  if (x.kind == VA_CONST)
  {
    if (t.kind == IK_PTR ? x.value == 0 : vc_ir_fits(t, (__int128)x.value)) return 0;
    snprintf(msg, sizeof msg, "%s: la costante %llu non sta in %s", chi,
             (unsigned long long)x.value, vc_ir_type_name(t));
    return fail(v, msg);
  }
  IrType xt = type_of(v, x);
  if (same(xt, t)) return 0;
  snprintf(msg, sizeof msg, "%s e' %s, ci vuole %s", chi, vc_ir_type_name(xt),
           vc_ir_type_name(t));
  return fail(v, msg);
}

static int want_ty(const Ver* v, IrType expect)
{
  char msg[128];
  if (same(v->o->ty, expect)) return 0;
  snprintf(msg, sizeof msg, "il risultato e' scritto %s, le regole danno %s",
           vc_ir_type_name(v->o->ty), vc_ir_type_name(expect));
  return fail(v, msg);
}

// Il tipo comune dei due operandi di add, sub, mul, di un confronto: quello
// di chi non e' una costante. Due costanti: il tipo dato (from).
static int operand_type(const Ver* v, IrType from, IrType* out)
{
  IrType ta = type_of(v, v->o->a), tb = type_of(v, v->o->b);
  if (ta.kind == IK_NONE) ta = tb;
  if (ta.kind == IK_NONE) ta = from;
  *out = ta;
  if (want(v, v->o->a, ta, "il primo operando")) return -1;
  return want(v, v->o->b, ta, "il secondo operando");
}

static int check_types(const Ver* v)
{
  const IrOp* o = v->o;
  IrType t;
  switch (o->op)
  {
    case IR_ADD:
    {
      IrType ta = type_of(v, o->a), tb = type_of(v, o->b);
      if (ta.kind == IK_PTR || tb.kind == IK_PTR)
      {
        Val n = ta.kind == IK_PTR ? o->b : o->a;
        IrType nt = type_of(v, n);
        if (n.kind != VA_CONST && !is_int(nt))
          return fail(v, "a un ptr si somma un intero");
        IrType p = { IK_PTR, 0 };
        return want_ty(v, p);
      }
      // non c'e' un ptr: due interi, come sub e mul
    }
    // fallthrough
    case IR_SUB:
    case IR_MUL:
    {
      // due costanti: il tipo degli operandi si legge dal risultato
      IrType from = o->ty;
      if (is_int(from)) from.bits = o->op == IR_MUL ? from.bits / 2 : from.bits - 1;
      if (operand_type(v, from, &t)) return -1;
      if (!is_int(t)) return fail(v, "add, sub e mul vogliono due interi");
      IrType r = t;
      if (o->op == IR_MUL)      r.bits = 2 * t.bits;
      else                      r.bits = t.bits + 1;
      if (o->op == IR_SUB)      r.kind = IK_S;
      if (r.bits > 64)          return fail(v, "un risultato esatto oltre 64 bit");
      return want_ty(v, r);
    }
    case IR_WRAP:
      if (!(o->ty.kind == IK_U || o->ty.kind == IK_S) || o->ty.bits != 32)
        return fail(v, "wrap riporta in u32 o s32");
      if (o->a.kind != VA_CONST && !is_int(type_of(v, o->a)))
        return fail(v, "wrap vuole un intero");
      return 0;
    case IR_SET:
    case IR_BR:
      if (o->a.kind == VA_CONST && o->b.kind == VA_CONST)
        return fail(v, "un confronto fra due costanti: lo calcola l'abbassamento");
      if (operand_type(v, o->cty, &t)) return -1;
      if (!same(t, o->cty)) return fail(v, "gli operandi non sono del tipo del confronto");
      if (t.kind == IK_BOOL && o->cmp != CMP_EQ && o->cmp != CMP_NE)
        return fail(v, "un bool si confronta solo con == e !=");
      if (o->op == IR_SET)
      {
        IrType b = { IK_BOOL, 0 };
        return want_ty(v, b);
      }
      return 0;
    case IR_MOV:
      return want(v, o->a, o->ty, "il valore");
    case IR_CALL:
    {
      int c = o->callee;
      if (o->nargs != v->ir->fnpar[c]) return fail(v, "il numero degli argomenti");
      for (int i = 0; i < o->nargs; ++i)
        if (want(v, o->args[i], v->ir->fpar[c][i], "un argomento")) return -1;
      return want_ty(v, v->ir->fret[c]);
    }
    case IR_RET:
      if (v->f->ret.kind == IK_NONE) return fail(v, "ret con un valore in una funzione void");
      return want(v, o->a, v->f->ret, "il valore restituito");
    case IR_RET_VOID:
      if (v->f->ret.kind != IK_NONE) return fail(v, "ret senza valore");
      return 0;
    case IR_ADDR:
    case IR_ADDRLOCAL:
    {
      IrType p = { IK_PTR, 0 };
      return want_ty(v, p);
    }
    case IR_ZERO:
    {
      IrType p = { IK_PTR, 0 };
      if (want(v, o->a, p, "la destinazione")) return -1;
      if (o->off <= 0 || o->off % 4) return fail(v, "zero scrive un multiplo di 4 byte, almeno 4");
      return 0;
    }
    case IR_COPY:
    {
      IrType p = { IK_PTR, 0 };
      if (want(v, o->a, p, "la destinazione") || want(v, o->b, p, "la sorgente")) return -1;
      if (o->off <= 0 || o->off % 4) return fail(v, "copy copia un multiplo di 4 byte, almeno 4");
      return 0;
    }
    case IR_LOAD:
    case IR_STORE:
    {
      IrType p = { IK_PTR, 0 };
      if (want(v, o->a, p, "l'indirizzo")) return -1;
      if (!(o->ty.kind == IK_PTR || (is_int(o->ty) && o->ty.bits == 32)))
        return fail(v, "in memoria si leggono e si scrivono u32, s32 e ptr");
      if (o->op == IR_STORE) return want(v, o->b, o->ty, "il valore scritto");
      return 0;
    }
    default:
      return 0;
  }
}

// Le letture di un'istruzione: ogni temporaneo e ogni variabile del giro
// letti sono scritti.
static int check_reads(const Ver* v, const Set* defined)
{
  const IrOp* o = v->o;
  Val r[2 + VC_MAX_PARAM];
  int n = 0;
  r[n++] = o->a;
  r[n++] = o->b;
  for (int i = 0; i < o->nargs; ++i) r[n++] = o->args[i];
  for (int i = 0; i < n; ++i)
    if (r[i].kind == VA_TEMP && !set_has(defined, r[i].n))
    {
      char msg[160];
      snprintf(msg, sizeof msg, "t%d letto senza essere scritto su ogni cammino (o vivo "
               "attraverso una call, un salto all'indietro o il bordo di un forall)", r[i].n);
      return fail(v, msg);
    }
    else if (r[i].kind == VA_VAR && v->f->vscope[r[i].n] &&
             !set_has(defined, VAR_BIT(r[i].n)))
    {
      char msg[160];
      snprintf(msg, sizeof msg, "%s, variabile del giro, letta senza essere scritta nel giro "
               "su ogni cammino", v->f->vars[r[i].n].name);
      return fail(v, msg);
    }
  return 0;
}

// La riga k sta nel corpo del forall della riga r (o piu' dentro)?
static int inside(int k, int r)
{
  for (int q = g_region[k]; q >= 0; q = g_region[q])
    if (q == r) return 1;
  return 0;
}

// La riga del forall: l'indice e gli estremi.
static int check_forall(const Ver* v, int k)
{
  const IrOp* o = v->o;
  IrType t = v->f->vty[o->d.n];
  if (v->f->vscope[o->d.n] != k + 1) return fail(v, "l'indice non e' una variabile del suo giro");
  if (!is_int(t) || t.bits != 32) return fail(v, "l'indice di un forall e' u32 o s32");
  if (o->a.kind == VA_TEMP || o->b.kind == VA_TEMP)
    return fail(v, "gli estremi di un forall sono variabili o costanti");
  if (want(v, o->a, t, "il primo estremo")) return -1;
  return want(v, o->b, t, "il secondo estremo");
}

// Le variabili di una riga: ognuna si vede qui, e nel corpo di un forall si
// scrive solo una variabile del suo giro.
static int check_vars(const Ver* v, const IrOp* ops, int k)
{
  const IrOp* o = v->o;
  char msg[160];
  Val r[3 + VC_MAX_PARAM];
  int n = 0;
  r[n++] = o->d;
  r[n++] = o->a;
  r[n++] = o->b;
  for (int i = 0; i < o->nargs; ++i) r[n++] = o->args[i];
  for (int i = 0; i < n; ++i)
  {
    if (r[i].kind != VA_VAR) continue;
    if (v->f->vloc[r[i].n])
    {
      snprintf(msg, sizeof msg, "'%s' e' in memoria: si legge e si scrive con addrlocal",
               v->f->vars[r[i].n].name);
      return fail(v, msg);
    }
    int sc = v->f->vscope[r[i].n];
    if (!sc || inside(k, sc - 1) || (i == 0 && o->op == IR_FORALL && sc - 1 == k)) continue;
    snprintf(msg, sizeof msg, "'%s' e' del forall della riga %d, e qui non si vede",
             v->f->vars[r[i].n].name, ops[sc - 1].line);
    return fail(v, msg);
  }
  if (o->d.kind == VA_VAR && o->op != IR_FORALL && g_region[k] >= 0 &&
      v->f->vscope[o->d.n] != g_region[k] + 1)
  {
    snprintf(msg, sizeof msg, "nel corpo di un forall si scrive '%s', che non e' del suo giro",
             v->f->vars[o->d.n].name);
    return fail(v, msg);
  }
  return 0;
}

static int verify_func(const IrUnit* ir, const IrFunc* f)
{
  const IrOp* ops = &ir->op[f->first];
  Ver v = { ir, f, NULL };
  if (f->ntemps > MAX_TEMPS)
    return vc_fail(f->nops ? ops[0].line : 0, "verificatore: %s ha %d temporanei, il tetto "
                   "e' %d", f->name, f->ntemps, MAX_TEMPS);

  // le etichette, e i salti all'indietro
  for (int k = 0; k < f->nops; ++k)
    if (ops[k].op == IR_LABEL)
    {
      v.o = &ops[k];
      if (g_label_pos[ops[k].label] >= 0) return fail(&v, "etichetta scritta due volte");
      g_label_pos[ops[k].label]  = k;
      g_label_func[ops[k].label] = f;
    }
  // i forall: ogni riga sa nel corpo di quale sta
  int open[VC_FORALL_LIVELLI], nopen = 0;
  for (int k = 0; k < f->nops; ++k)
  {
    v.o = &ops[k];
    g_region[k] = nopen ? open[nopen - 1] : -1;
    if (ops[k].op == IR_FORALL)
    {
      if (nopen == VC_FORALL_LIVELLI)
      {
        char msg[64];
        snprintf(msg, sizeof msg, "piu' di %d forall uno dentro l'altro", VC_FORALL_LIVELLI);
        return fail(&v, msg);
      }
      open[nopen++] = k;
    }
    else if (ops[k].op == IR_ENDFORALL)
    {
      if (!nopen) return fail(&v, "un endforall senza il suo forall");
      --nopen;
    }
  }
  if (nopen)
  {
    v.o = &ops[open[nopen - 1]];
    return fail(&v, "il forall non ha il suo endforall");
  }
  for (int k = 0; k < f->nops; ++k)
    if (ops[k].op == IR_JMP || ops[k].op == IR_BR)
    {
      v.o = &ops[k];
      int l = ops[k].label;
      if (l < 1 || l > ir->nlabels || g_label_pos[l] < 0 || g_label_func[l] != f)
        return fail(&v, "il salto non ha la sua etichetta in questa funzione");
      if (g_region[g_label_pos[l]] != g_region[k])
        return fail(&v, "un salto entra in un forall o ne esce");
      if (g_label_pos[l] <= k) g_backward[l] = 1;
    }
  if (f->nops == 0 || (ops[f->nops - 1].op != IR_RET && ops[f->nops - 1].op != IR_RET_VOID &&
                       ops[f->nops - 1].op != IR_JMP))
    return vc_fail(f->nops ? ops[f->nops - 1].line : 0,
                   "verificatore: %s cade oltre la sua ultima riga", f->name);

  // il tipo di ogni temporaneo: uno solo
  for (int t = 0; t <= f->ntemps; ++t) g_ttype[t].kind = IK_NONE;
  for (int k = 0; k < f->nops; ++k)
  {
    v.o = &ops[k];
    if (ops[k].d.kind != VA_TEMP) continue;
    int t = ops[k].d.n;
    if (t < 1 || t > f->ntemps) return fail(&v, "un temporaneo oltre ntemps");
    if (g_ttype[t].kind == IK_NONE) g_ttype[t] = ops[k].ty;
    else if (!same(g_ttype[t], ops[k].ty)) return fail(&v, "un temporaneo con due tipi");
  }

  // le righe, in ordine
  Set defined;
  set_none(&defined);
  int falls = 1;                            // la riga prima cade in questa
  for (int k = 0; k < f->nops; ++k)
  {
    const IrOp* o = &ops[k];
    v.o = o;
    if (o->op == IR_LABEL)
    {
      int l = o->label, s = g_slot[l];
      if (g_backward[l])
      {
        // le variabili del giro scritte prima del ciclo lo restano: il
        // salto all'indietro non ne cancella nessuna
        if (!falls)
        {
          if (s >= 0) defined = g_pending[s];
          else        set_none(&defined);
        }
        else if (s >= 0)
          set_and(&defined, &g_pending[s]);
        set_no_temps(&defined);
      }
      else if (s >= 0)
      {
        if (falls) set_and(&defined, &g_pending[s]);
        else       defined = g_pending[s];
      }
      else if (!falls)
        set_all(&defined);                  // nessuno ci arriva
      if (s >= 0) { g_pending_used[s] = 0; g_slot[l] = -1; }
      falls = 1;
      continue;
    }
    if (o->op == IR_FORALL && check_forall(&v, k)) return -1;
    if ((o->op == IR_RET || o->op == IR_RET_VOID) && g_region[k] >= 0)
      return fail(&v, "ret nel corpo di un forall");
    if (check_vars(&v, ops, k) || check_reads(&v, &defined) || check_types(&v)) return -1;
    if (o->d.kind == VA_VAR && !same(f->vty[o->d.n], o->ty))
      return fail(&v, "la variabile e' di un altro tipo");
    if (o->op == IR_CALL || o->op == IR_FORALL || o->op == IR_ENDFORALL)
      set_no_temps(&defined);               // niente vive attraverso una call o un bordo
    if (o->d.kind == VA_TEMP) set_add(&defined, o->d.n);
    if (o->d.kind == VA_VAR && f->vscope[o->d.n]) set_add(&defined, VAR_BIT(o->d.n));
    if (o->op == IR_JMP || o->op == IR_BR)
    {
      int l = o->label;
      if (!g_backward[l])
      {
        int s = g_slot[l];
        if (s < 0)
        {
          for (s = 0; s < MAX_PENDING && g_pending_used[s]; ++s) {}
          if (s == MAX_PENDING)
            return fail(&v, "troppi salti in avanti in sospeso");
          g_pending_used[s] = 1;
          g_slot[l] = s;
          g_pending[s] = defined;
        }
        else
          set_and(&g_pending[s], &defined);
      }
    }
    falls = o->op != IR_JMP && o->op != IR_RET && o->op != IR_RET_VOID;
  }
  return 0;
}

int vc_verify(const IrUnit* ir)
{
  for (int l = 0; l <= ir->nlabels; ++l)
  {
    g_label_pos[l] = -1;
    g_backward[l]  = 0;
    g_slot[l]      = -1;
  }
  memset(g_pending_used, 0, sizeof g_pending_used);
  for (int i = 0; i < ir->nfunc; ++i)
    if (verify_func(ir, &ir->func[i])) return -1;
  return 0;
}
