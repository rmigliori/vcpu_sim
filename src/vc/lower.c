// ---------------------------------------------------------------------------
//  lower.c — la fase 3 di vc: dall'albero all'IR (27/12/2026, §3.126; i
//  salti §3.127; sint32 §3.128; la memoria §3.131; gli array e il for
//  §3.133; l'IR esatto §3.138).
//
//  Qui vivono le regole del C, non quelle della macchina. L'IR e' ESATTO
//  (docs/proposta-vc.md, sezione 8): un'istruzione aritmetica da' il numero
//  vero, e la riduzione modulo 2^32 che il C impone a uint32 e sint32 (la
//  regola 16 di §3.118; sint32 come gcc -fwrapv) e' un'istruzione a parte:
//
//      a + 1u    ->    t1 = add a, 1   ; u33   s - 1    ->  t1 = sub s, 1   ; s33
//                      t2 = wrap.u32 t1                     t2 = wrap.s32 t1
//
//  I NOMI DELL'IR:
//
//      u32, s32    un intero senza segno / con segno a 32 bit; uN e sN a N bit
//      ptr, bool   un indirizzo (senza segno); 0 o 1
//      add, sub    il risultato esatto: due tipi a n bit danno n+1 bit. La
//                  differenza di due u32 puo' essere negativa (3 - 5 = -2),
//                  quindi e' s33: va da -2^32 a 2^32-1
//      mul         il risultato esatto: 2n bit (u32 * u32 e' u64)
//      wrap.u32    a modulo 2^32, in [0, 2^32): 3u - 5u da' 4294967294
//      wrap.s32    a modulo 2^32, in [-2^31, 2^31)
//      load.T      i byte di T letti come T; store.T li scrive
//      set, if     i confronti, senza segno nel nome: il segno e' del tipo
//
//  Un parametro arriva gia' nel suo tipo -- lo garantisce chi chiama, come
//  qui lo garantisce il valore restituito. Un boolean vale 0 o 1.
//
//  -x e' 0 - x, poi wrap.s32. Le conversioni (uint32) e (sint32) non hanno
//  un'istruzione propria: sono un wrap. (sint32) di un uint32 oltre
//  0x7FFFFFFF da' il valore modulo 2^32, come gcc (deciso il 27/12, §3.128:
//  il C lo lascia all'implementazione, 6.3.1.3).
//
//  UNA CHIAMATA (§3.130) e' un'operazione sola, t = call f(a, b): gli
//  argomenti sono valori dell'IR, e in quali registri vanno lo decide il
//  backend. types.c garantisce che una chiamata stia da sola nella sua
//  istruzione: nessun temporaneo la attraversa. Una funzione void che arriva
//  in fondo ha il suo ret implicito.
//
//  LE CONDIZIONI DIVENTANO SALTI. Una condizione di if o while non si calcola
//  come valore: lower_branch() salta all'etichetta quando la condizione vale
//  `when`, e se no prosegue. && e || saltano oltre il secondo operando, come
//  il C (6.5.13, 6.5.14). Un confronto che serve come VALORE (return a < b)
//  diventa un IR_SET; un && o un || come valore passa dai salti e da due mov.
//  Un confronto fra due costanti si calcola qui (§3.140): 3u < 5u e' 1, e
//  in una condizione diventa un goto o niente, come TRUE e FALSE.
//
//      while (x != y) { ... }  ->  L1:
//                                  if x == y goto L2
//                                  ...
//                                  goto L1
//                                  L2:
//
//  LA MEMORIA (§3.131). Una globale, un campo, *p sono un indirizzo -- una
//  base e un offset costante -- e una load o una store:
//
//      sem->resources = sem->resources - 1   ->  t1 = load.s32 [sem + 8]
//                                                t2 = sub t1, 1
//                                                t3 = wrap.s32 t2
//                                                store.s32 [sem + 8], t3
//
//  Gli offset li ha calcolati il parser, coi puntatori a VC_PTR_SIZE byte.
//  Un puntatore e' un numero senza segno; il cast fra una struttura e il suo
//  primo campo non cambia l'indirizzo (offset 0), quindi non e' niente.
//
//  GLI ARRAY (§3.133). a[i] e' l'indirizzo di a piu' i per la misura di un
//  elemento: con i costante, un offset in piu' (pcb[3].queue.count ->
//  [t + 56]); con i variabile, una mul e una add. Il prodotto e' esatto
//  (u64, o s64 per un indice sint32: anche negativo), e un ptr piu' un
//  intero e' un ptr. Un array usato come valore (types.c: decay) e' il suo
//  indirizzo. x++ e' x = x + 1, col suo wrap; il for e' un while col passo
//  in fondo al corpo.
//
//  L'ORDINE IN UN ASSEGNAMENTO: prima il valore di destra, poi l'indirizzo
//  di sinistra. Il C non lo fissa (6.5.16); vc fa cosi' perche' con una
//  chiamata a destra nessun temporaneo la attraversa. Un programma che ne
//  dipende ha un baco suo (MISRA 13.2): `current->state = f(a)` con f che
//  cambia current. gcc -m32 legge current PRIMA della chiamata (misurato il
//  28/12, §3.131).
// ---------------------------------------------------------------------------
#include "vc.h"

#include <stdarg.h>
#include <string.h>

typedef struct
{
  IrUnit* ir;
  IrFunc* f;
} Lower;

static const Val g_none = { VA_CONST, 0, 0 };

static Val temp(int n)
{
  Val v = { VA_TEMP, n, 0 };
  return v;
}

static Val konst(uint64_t value)
{
  Val v = { VA_CONST, 0, value };
  return v;
}

static IrType ity(IrKind kind, int bits)
{
  IrType t = { kind, bits };
  return t;
}

// Il tipo dell'IR di un tipo di VC: le strutture e void non sono valori.
static IrType ir_type_of(Type t)
{
  if (t == TY_UINT32) return ity(IK_U, 32);
  if (t == TY_SINT32) return ity(IK_S, 32);
  if (t == TY_BOOL)   return ity(IK_BOOL, 0);
  if (t == TY_NULL || vc_is_ptr(t)) return ity(IK_PTR, 0);
  return ity(IK_NONE, 0);
}

// Il tipo esatto di a + b o a - b, con gli operandi di tipo t (VC non
// mescola: i due sono dello stesso tipo). Un bit in piu'; la differenza ha
// sempre il segno, perche' anche fra due u32 puo' essere negativa.
static IrType exact_addsub(IrOpKind op, IrType t)
{
  if (op == IR_SUB || t.kind == IK_S) return ity(IK_S, t.bits + 1);
  return ity(IK_U, t.bits + 1);
}

static IrOp* emit(Lower* c, IrOpKind op, int line)
{
  if (c->ir->nops >= VC_MAX_IR)
  {
    vc_fail(line, "troppe operazioni nell'IR (il tetto e' %d)", VC_MAX_IR);
    return NULL;
  }
  IrOp* o = &c->ir->op[c->ir->nops++];
  memset(o, 0, sizeof *o);
  o->op   = op;
  o->d    = g_none;
  o->a    = g_none;
  o->b    = g_none;
  o->line = line;
  ++c->f->nops;
  return o;
}

static int new_label(Lower* c)
{
  return ++c->ir->nlabels;
}

static int emit_label(Lower* c, int label, int line)
{
  IrOp* o = emit(c, IR_LABEL, line);
  if (!o) return -1;
  o->label = label;
  return 0;
}

static int emit_jmp(Lower* c, int label, int line)
{
  IrOp* o = emit(c, IR_JMP, line);
  if (!o) return -1;
  o->label = label;
  return 0;
}

// d = a; ty e' il tipo di d.
static int emit_mov(Lower* c, Val d, Val a, IrType ty, int line)
{
  IrOp* o = emit(c, IR_MOV, line);
  if (!o) return -1;
  o->d  = d;
  o->a  = a;
  o->ty = ty;
  return 0;
}

static int is_compare(ExprKind k)
{
  return k == EX_EQ || k == EX_NE || k == EX_LT || k == EX_LE || k == EX_GT || k == EX_GE;
}

// Il confronto di e, senza segno nel nome: il segno e' del tipo degli
// operandi (types.c li vuole dello stesso tipo), che va in IrOp.cty.
static Cmp cmp_of(const Expr* e)
{
  switch (e->kind)
  {
    case EX_EQ: return CMP_EQ;
    case EX_NE: return CMP_NE;
    case EX_LT: return CMP_LT;
    case EX_LE: return CMP_LE;
    case EX_GT: return CMP_GT;
    default:    return CMP_GE;
  }
}

// Un confronto fra due costanti (§3.140): due numeri dell'IR, sempre >= 0
// (un negativo passa da una sub), quindi una risposta sola, qualunque sia il
// tipo. Lo calcola l'abbassamento, e il verificatore non lo vuole: nel testo
// il tipo di un confronto viene dagli operandi, e fra due costanti non c'e'.
static int fold(Cmp c, uint64_t a, uint64_t b)
{
  switch (c)
  {
    case CMP_EQ: return a == b;
    case CMP_NE: return a != b;
    case CMP_LT: return a < b;
    case CMP_LE: return a <= b;
    case CMP_GT: return a > b;
    default:     return a >= b;
  }
}

static Cmp negate(Cmp c)
{
  switch (c)
  {
    case CMP_EQ: return CMP_NE;
    case CMP_NE: return CMP_EQ;
    case CMP_LT: return CMP_GE;
    case CMP_GE: return CMP_LT;
    case CMP_GT: return CMP_LE;
    default:     return CMP_GT;
  }
}

static int lower_branch(Lower* c, const Expr* e, int when, int label);
static int lower_value(Lower* c, const Expr* e, Val* out);

// L'indirizzo di una globale, di un campo, di *p o di una locale in memoria:
// una base e un offset.
static int lower_addr(Lower* c, const Expr* e, Val* base, int* off)
{
  switch (e->kind)
  {
    case EX_VAR:                            // una locale in memoria (§3.146)
    {
      if (!c->f->vloc[e->var])
        return vc_fail(e->line, "lower: '%s' non e' in memoria", c->f->vars[e->var].name);
      IrOp* o = emit(c, IR_ADDRLOCAL, e->line);
      if (!o) return -1;
      o->d   = temp(++c->f->ntemps);
      o->ty  = ity(IK_PTR, 0);
      o->sym = c->f->vloc[e->var] - 1;
      *base = o->d;
      *off  = 0;
      return 0;
    }
    case EX_GLOBAL:
    {
      IrOp* o = emit(c, IR_ADDR, e->line);
      if (!o) return -1;
      o->d   = temp(++c->f->ntemps);
      o->ty  = ity(IK_PTR, 0);
      o->sym = e->var;
      *base = o->d;
      *off  = 0;
      return 0;
    }
    case EX_DEREF:
      *off = 0;
      return lower_value(c, e->l, base);
    case EX_MEMBER:
      if (e->arrow)
      {
        if (lower_value(c, e->l, base)) return -1;
        *off = e->off;
        return 0;
      }
      if (lower_addr(c, e->l, base, off)) return -1;
      *off += e->off;
      return 0;
    case EX_INDEX:
    {
      int size = vc_size_of(e->type);
      if (e->r->kind == EX_CONST)
      {
        if (lower_addr(c, e->l, base, off)) return -1;
        *off += (int)e->r->value * size;
        return 0;
      }
      // prima l'indice scalato, che puo' essere un conto, poi l'indirizzo
      // dell'array: cosi' l'indirizzo non tiene un registro mentre si calcola
      // l'indice. L'indice non ha chiamate ne' effetti: l'ordine non cambia
      // niente
      Val i = g_none;
      if (lower_value(c, e->r, &i)) return -1;
      // il prodotto esatto: 2n bit, col segno dell'indice
      IrType it = ir_type_of(e->r->type);
      IrOp* m = emit(c, IR_MUL, e->line);
      if (!m) return -1;
      m->d  = temp(++c->f->ntemps);
      m->ty = ity(it.kind, 2 * it.bits);
      m->a  = i;
      m->b  = konst((uint64_t)size);
      if (lower_addr(c, e->l, base, off)) return -1;
      IrOp* a = emit(c, IR_ADD, e->line);
      if (!a) return -1;
      a->d  = temp(++c->f->ntemps);
      a->ty = ity(IK_PTR, 0);
      a->a  = *base;
      a->b  = m->d;
      *base = a->d;
      return 0;
    }
    default:
      return vc_fail(e->line, "lower: indirizzo sconosciuto (%d)", (int)e->kind);
  }
}

// Gli argomenti, poi la chiamata; *out e' l'operazione, perche' chi chiama
// ne scelga la destinazione (nessuna, per void o per (void)f(x)).
static int lower_call(Lower* c, const Expr* e, IrOp** out)
{
  Val args[VC_MAX_PARAM];
  for (int i = 0; i < e->nargs; ++i)
    if (lower_value(c, e->args[i], &args[i])) return -1;
  IrOp* o = emit(c, IR_CALL, e->line);
  if (!o) return -1;
  o->ty     = ir_type_of(e->type);
  o->callee = e->callee;
  o->nargs  = e->nargs;
  for (int i = 0; i < e->nargs; ++i) o->args[i] = args[i];
  *out = o;
  return 0;
}

// La riduzione del C: un valore esatto riportato nel tipo `type`, wrap.u32
// per uint32, wrap.s32 per sint32.
static int wrap(Lower* c, Type type, Val a, int line, Val* out)
{
  IrOp* z = emit(c, IR_WRAP, line);
  if (!z) return -1;
  z->d  = temp(++c->f->ntemps);
  z->ty = type == TY_SINT32 ? ity(IK_S, 32) : ity(IK_U, 32);
  z->a  = a;
  *out = z->d;
  return 0;
}

// Cio' che sta in memoria, letto: una globale, un campo, *p, a[i], una
// locale in memoria.
static int lower_load(Lower* c, const Expr* e, Val* out)
{
  Val base = g_none;
  int off = 0;
  if (lower_addr(c, e, &base, &off)) return -1;
  if (e->decay)                             // un array come valore: &a[0]
  {
    *out = base;
    return 0;
  }
  IrOp* o = emit(c, IR_LOAD, e->line);
  if (!o) return -1;
  o->d   = temp(++c->f->ntemps);
  o->ty  = ir_type_of(e->type);
  o->a   = base;
  o->off = off;
  *out = o->d;
  return 0;
}

// L'indirizzo di e come un valore: la base, piu' l'offset se c'e'.
static int addr_value(Lower* c, const Expr* e, Val* out)
{
  int off = 0;
  if (lower_addr(c, e, out, &off)) return -1;
  if (off == 0) return 0;
  IrOp* o = emit(c, IR_ADD, e->line);
  if (!o) return -1;
  o->d  = temp(++c->f->ntemps);
  o->ty = ity(IK_PTR, 0);
  o->a  = *out;
  o->b  = konst((uint64_t)off);
  *out = o->d;
  return 0;
}

// La copia intera, dst = src fra due strutture dello stesso tipo (§3.146):
// l'indirizzo della sorgente, quello della destinazione, copy.
static int lower_copy(Lower* c, const Expr* dst, const Expr* src, int line)
{
  Val a = g_none, b = g_none;
  if (addr_value(c, src, &b) || addr_value(c, dst, &a)) return -1;
  IrOp* o = emit(c, IR_COPY, line);
  if (!o) return -1;
  o->a   = a;
  o->b   = b;
  o->off = vc_size_of(dst->type);
  return 0;
}

static int lower_value(Lower* c, const Expr* e, Val* out)
{
  switch (e->kind)
  {
    case EX_VAR:
      if (c->f->vloc[e->var]) return lower_load(c, e, out);   // in memoria
      out->kind = VA_VAR; out->n = e->var; out->value = 0;
      return 0;
    case EX_CONST:
      *out = konst(e->value);
      return 0;
    case EX_NULL:
      *out = konst(0);
      return 0;
    case EX_GLOBAL:
    case EX_MEMBER:
    case EX_DEREF:
    case EX_INDEX:
      return lower_load(c, e, out);
    case EX_ADDR:
    {
      Val base = g_none;
      int off = 0;
      if (lower_addr(c, e->l, &base, &off)) return -1;
      if (off == 0)
      {
        *out = base;
        return 0;
      }
      IrOp* o = emit(c, IR_ADD, e->line);
      if (!o) return -1;
      o->d  = temp(++c->f->ntemps);
      o->ty = ity(IK_PTR, 0);
      o->a  = base;
      o->b  = konst((uint64_t)off);
      *out = o->d;
      return 0;
    }
    case EX_ADD:
    case EX_SUB:
    case EX_NEG:
    {
      Val a = konst(0), b = g_none;
      if (e->kind == EX_NEG)
      {
        if (lower_value(c, e->l, &b)) return -1;
      }
      else if (lower_value(c, e->l, &a) || lower_value(c, e->r, &b))
        return -1;
      IrOp* o = emit(c, e->kind == EX_ADD ? IR_ADD : IR_SUB, e->line);
      if (!o) return -1;
      o->d  = temp(++c->f->ntemps);
      o->ty = exact_addsub(o->op, ir_type_of(e->type));
      o->a  = a;
      o->b  = b;
      return wrap(c, e->type, o->d, e->line, out);
    }
    case EX_CALL:
    {
      IrOp* o;
      if (lower_call(c, e, &o)) return -1;
      o->d = temp(++c->f->ntemps);
      *out = o->d;
      return 0;
    }
    case EX_CAST:
    {
      Val a = g_none;
      if (lower_value(c, e->l, &a)) return -1;
      if (e->type == e->l->type || vc_is_ptr(e->type))
      {
        *out = a;                           // fra puntatori: lo stesso indirizzo
        return 0;
      }
      return wrap(c, e->type, a, e->line, out);
    }
    case EX_NOT:
    {
      Val a = g_none;
      if (lower_value(c, e->l, &a)) return -1;
      if (a.kind == VA_CONST)               // !TRUE, !FALSE
      {
        *out = konst(a.value == 0);
        return 0;
      }
      IrOp* o = emit(c, IR_SET, e->line);
      if (!o) return -1;
      o->d   = temp(++c->f->ntemps);
      o->ty  = ity(IK_BOOL, 0);
      o->cty = ity(IK_BOOL, 0);
      o->cmp = CMP_EQ;
      o->a   = a;
      o->b   = konst(0);
      *out = o->d;
      return 0;
    }
    case EX_AND:
    case EX_OR:
    {
      // t = 1 se vale, 0 se no: un solo temporaneo scritto in due rami
      int lf = new_label(c), lend = new_label(c);
      Val t = temp(++c->f->ntemps);
      IrType b = ity(IK_BOOL, 0);
      if (lower_branch(c, e, 0, lf)) return -1;
      if (emit_mov(c, t, konst(1), b, e->line) || emit_jmp(c, lend, e->line)) return -1;
      if (emit_label(c, lf, e->line) || emit_mov(c, t, konst(0), b, e->line)) return -1;
      if (emit_label(c, lend, e->line)) return -1;
      *out = t;
      return 0;
    }
    default:
      break;
  }
  if (!is_compare(e->kind))
    return vc_fail(e->line, "lower: espressione sconosciuta (%d)", (int)e->kind);
  Val a = g_none, b = g_none;
  if (lower_value(c, e->l, &a) || lower_value(c, e->r, &b)) return -1;
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    *out = konst((uint64_t)fold(cmp_of(e), a.value, b.value));
    return 0;
  }
  IrOp* o = emit(c, IR_SET, e->line);
  if (!o) return -1;
  o->d   = temp(++c->f->ntemps);
  o->ty  = ity(IK_BOOL, 0);
  o->cty = ir_type_of(e->l->type);
  o->cmp = cmp_of(e);
  o->a   = a;
  o->b   = b;
  *out = o->d;
  return 0;
}

// Salta a `label` se e vale `when` (1 o 0); se no prosegue.
static int lower_branch(Lower* c, const Expr* e, int when, int label)
{
  switch (e->kind)
  {
    case EX_NOT:
      return lower_branch(c, e->l, !when, label);
    case EX_AND:
      if (!when)
        return lower_branch(c, e->l, 0, label) || lower_branch(c, e->r, 0, label);
      else
      {
        int skip = new_label(c);
        if (lower_branch(c, e->l, 0, skip) || lower_branch(c, e->r, 1, label)) return -1;
        return emit_label(c, skip, e->line);
      }
    case EX_OR:
      if (when)
        return lower_branch(c, e->l, 1, label) || lower_branch(c, e->r, 1, label);
      else
      {
        int skip = new_label(c);
        if (lower_branch(c, e->l, 1, skip) || lower_branch(c, e->r, 0, label)) return -1;
        return emit_label(c, skip, e->line);
      }
    case EX_CONST:                          // TRUE, FALSE
      return (e->value != 0) == (when != 0) ? emit_jmp(c, label, e->line) : 0;
    case EX_CALL:                           // un boolean restituito: 0 o 1
    {
      Val t = g_none;
      if (lower_value(c, e, &t)) return -1;
      IrOp* o = emit(c, IR_BR, e->line);
      if (!o) return -1;
      o->cty   = ity(IK_BOOL, 0);
      o->cmp   = when ? CMP_NE : CMP_EQ;
      o->a     = t;
      o->b     = konst(0);
      o->label = label;
      return 0;
    }
    case EX_VAR:                            // un boolean: 0 o 1
    {
      IrOp* o = emit(c, IR_BR, e->line);
      if (!o) return -1;
      o->cty   = ity(IK_BOOL, 0);
      o->cmp   = when ? CMP_NE : CMP_EQ;
      o->a.kind = VA_VAR;
      o->a.n   = e->var;
      o->b     = konst(0);
      o->label = label;
      return 0;
    }
    default:
      break;
  }
  if (!is_compare(e->kind))
    return vc_fail(e->line, "lower: condizione sconosciuta (%d)", (int)e->kind);
  Val a = g_none, b = g_none;
  if (lower_value(c, e->l, &a) || lower_value(c, e->r, &b)) return -1;
  if (a.kind == VA_CONST && b.kind == VA_CONST)   // come TRUE e FALSE, qui sopra
    return fold(cmp_of(e), a.value, b.value) == (when != 0) ? emit_jmp(c, label, e->line) : 0;
  IrOp* o = emit(c, IR_BR, e->line);
  if (!o) return -1;
  o->cty   = ir_type_of(e->l->type);
  o->cmp   = when ? cmp_of(e) : negate(cmp_of(e));
  o->a     = a;
  o->b     = b;
  o->label = label;
  return 0;
}

// v va in lhs: una locale (mov) o la memoria (store), l'indirizzo calcolato
// dopo il valore (vedi in testa).
static int store_to(Lower* c, const Expr* lhs, Val v, int line)
{
  if (lhs->kind == EX_VAR && !c->f->vloc[lhs->var])
  {
    Val d = { VA_VAR, lhs->var, 0 };
    return emit_mov(c, d, v, c->f->vty[lhs->var], line);
  }
  Val base = g_none;
  int off = 0;
  if (lower_addr(c, lhs, &base, &off)) return -1;
  IrOp* o = emit(c, IR_STORE, line);
  if (!o) return -1;
  o->ty  = ir_type_of(lhs->type);
  o->a   = base;
  o->b   = v;
  o->off = off;
  return 0;
}

static int lower_stmts(Lower* c, const Stmt* s)
{
  for (; s != NULL; s = s->next)
  {
    switch (s->kind)
    {
      case ST_DECL:
      {
        Val v = g_none, d = { VA_VAR, s->var, 0 };
        if (c->f->vloc[s->var])             // in memoria: una copy, o una store
        {
          Expr x;
          memset(&x, 0, sizeof x);
          x.kind = EX_VAR;
          x.line = s->line;
          x.var  = s->var;
          x.type = c->f->vars[s->var].type;
          if (s->zero)                      // = { 0 }: tutto l'oggetto (§3.148)
          {
            Val a = g_none;
            if (addr_value(c, &x, &a)) return -1;
            IrOp* o = emit(c, IR_ZERO, s->line);
            if (!o) return -1;
            o->a   = a;
            o->off = vc_size_of(x.type);
          }
          else if (vc_is_struct(x.type))
          {
            if (lower_copy(c, &x, s->e, s->line)) return -1;
          }
          else if (lower_value(c, s->e, &v) || store_to(c, &x, v, s->line))
            return -1;
          break;
        }
        if (lower_value(c, s->e, &v) || emit_mov(c, d, v, c->f->vty[s->var], s->line))
          return -1;
        break;
      }
      case ST_ASSIGN:
      {
        Val v = g_none;
        if (vc_is_struct(s->lhs->type))     // la copia intera
        {
          if (lower_copy(c, s->lhs, s->e, s->line)) return -1;
          break;
        }
        if (lower_value(c, s->e, &v) || store_to(c, s->lhs, v, s->line)) return -1;
        break;
      }
      case ST_INCR:
      {
        Val v = g_none, r = g_none;
        if (lower_value(c, s->lhs, &v)) return -1;
        IrOp* o = emit(c, s->delta > 0 ? IR_ADD : IR_SUB, s->line);
        if (!o) return -1;
        o->d  = temp(++c->f->ntemps);
        o->ty = exact_addsub(o->op, ir_type_of(s->lhs->type));
        o->a  = v;
        o->b  = konst(1);
        if (wrap(c, s->lhs->type, o->d, s->line, &r) || store_to(c, s->lhs, r, s->line))
          return -1;
        break;
      }
      case ST_FOR:
      {
        int ltop = new_label(c), lend = new_label(c);
        if (lower_stmts(c, s->init) || emit_label(c, ltop, s->line)) return -1;
        if (lower_branch(c, s->e, 0, lend)) return -1;
        if (lower_stmts(c, s->body) || lower_stmts(c, s->step)) return -1;
        if (emit_jmp(c, ltop, s->line) || emit_label(c, lend, s->line)) return -1;
        break;
      }
      case ST_RETURN:
      {
        if (!s->e)
        {
          if (!emit(c, IR_RET_VOID, s->line)) return -1;
          break;
        }
        Val v = g_none;
        if (lower_value(c, s->e, &v)) return -1;
        IrOp* o = emit(c, IR_RET, s->line);
        if (!o) return -1;
        o->a = v;
        break;
      }
      case ST_CALL:
      {
        IrOp* o;
        if (lower_call(c, s->e, &o)) return -1;
        break;
      }
      case ST_IF:
      {
        int lelse = new_label(c);
        if (lower_branch(c, s->e, 0, lelse) || lower_stmts(c, s->body)) return -1;
        if (s->els)
        {
          int lend = new_label(c);
          if (emit_jmp(c, lend, s->line) || emit_label(c, lelse, s->line)) return -1;
          if (lower_stmts(c, s->els) || emit_label(c, lend, s->line)) return -1;
        }
        else if (emit_label(c, lelse, s->line))
          return -1;
        break;
      }
      case ST_USE:                          // (void)p: nessun codice
        break;
      case ST_WHILE:
      {
        int ltop = new_label(c), lend = new_label(c);
        if (emit_label(c, ltop, s->line) || lower_branch(c, s->e, 0, lend)) return -1;
        if (lower_stmts(c, s->body)) return -1;
        if (emit_jmp(c, ltop, s->line) || emit_label(c, lend, s->line)) return -1;
        break;
      }
    }
  }
  return 0;
}

// LE LOCALI IN MEMORIA (§3.146): una variabile di cui il corpo prende
// l'indirizzo, in un punto qualunque (&x, anche di un parametro).
static void addressed_expr(const Expr* e, int* mem)
{
  if (!e) return;
  if (e->kind == EX_ADDR && e->l->kind == EX_VAR) mem[e->l->var] = 1;
  addressed_expr(e->l, mem);
  addressed_expr(e->r, mem);
  for (int i = 0; i < e->nargs; ++i) addressed_expr(e->args[i], mem);
}

static void addressed_stmts(const Stmt* s, int* mem)
{
  for (; s != NULL; s = s->next)
  {
    addressed_expr(s->e, mem);
    addressed_expr(s->lhs, mem);
    addressed_stmts(s->init, mem);
    addressed_stmts(s->step, mem);
    addressed_stmts(s->body, mem);
    addressed_stmts(s->els, mem);
  }
}

// Le locali in memoria di f: le strutture, e le variabili indirizzate. Il
// nome e' quello della stampa (m, e m.2 in un blocco fratello): un oggetto
// del C ha un nome solo nell'IR.
static int plan_locals(const Func* src, IrFunc* f)
{
  int mem[VC_MAX_VARS] = { 0 };
  addressed_stmts(src->body, mem);
  for (int v = 0; v < src->nvars; ++v)
  {
    if (!mem[v] && !vc_is_struct(src->vars[v].type)) continue;
    if (f->nlocals == VC_MAX_LOCALS)
      return vc_fail(src->vars[v].line, "piu' di %d locali in memoria in '%s'", VC_MAX_LOCALS,
                     src->name);
    int same = 0;
    for (int i = 0; i < v; ++i) same += strcmp(src->vars[i].name, src->vars[v].name) == 0;
    char name[VC_NAME + 16];
    if (same) snprintf(name, sizeof name, "%s.%d", src->vars[v].name, same + 1);
    else      snprintf(name, sizeof name, "%s", src->vars[v].name);
    if (strlen(name) >= VC_NAME)
      return vc_fail(src->vars[v].line, "'%s': un nome troppo lungo per l'IR", name);
    memcpy(f->lname[f->nlocals], name, VC_NAME);
    f->lsize[f->nlocals] = vc_size_of(src->vars[v].type);
    f->vloc[v] = ++f->nlocals;
  }
  return 0;
}

int vc_lower(const Unit* u, IrUnit* ir)
{
  ir->nfunc   = 0;
  ir->nops    = 0;
  ir->nlabels = 0;
  ir->nfname  = u->nfunc;
  for (int i = 0; i < u->nfunc; ++i)
  {
    const Func* src = &u->func[i];
    memcpy(ir->fname[i], src->name, VC_NAME);
    ir->fbody[i] = src->has_body;
    ir->ffunc[i] = -1;
    ir->fret[i]  = ir_type_of(src->ret);
    ir->fnpar[i] = src->nparams;
    for (int k = 0; k < src->nparams; ++k) ir->fpar[i][k] = ir_type_of(src->vars[k].type);
  }
  ir->nglob = u->nglob;
  for (int i = 0; i < u->nglob; ++i)
  {
    const Global* g = &u->glob[i];
    memcpy(ir->gname[i], g->name, VC_NAME);
    ir->gsize[i]    = vc_size_of(g->type);
    ir->gdefined[i] = g->defined;
    ir->gstatic[i]  = g->is_static;
  }
  for (int i = 0; i < u->nfunc; ++i)
  {
    const Func* src = &u->func[i];
    if (!src->has_body) continue;           // esterna: la nomina chi la chiama
    ir->ffunc[i] = ir->nfunc;
    IrFunc* f = &ir->func[ir->nfunc++];
    memset(f, 0, sizeof *f);
    memcpy(f->name, src->name, VC_NAME);
    f->nparams = src->nparams;
    f->nvars   = src->nvars;
    memcpy(f->vars, src->vars, sizeof f->vars);
    for (int v = 0; v < src->nvars; ++v) f->vty[v] = ir_type_of(src->vars[v].type);
    f->ret   = ir_type_of(src->ret);
    f->first = ir->nops;
    if (plan_locals(src, f)) return -1;

    Lower c = { ir, f };
    if (lower_stmts(&c, src->body)) return -1;
    // una void che arriva in fondo: il ret che il sorgente non scrive
    const Stmt* last = src->body;
    while (last && last->next) last = last->next;
    if (src->ret == TY_VOID && (!last || last->kind != ST_RETURN) &&
        !emit(&c, IR_RET_VOID, src->end_line))
      return -1;
  }
  return 0;
}

// --- la stampa: vc --emit-ir ------------------------------------------------
//
// La forma della sezione 8: in testa la riga "memoria:", le globali e le
// funzioni esterne, poi ogni funzione coi tipi dei parametri, quello
// restituito e quelli delle locali (var). Un temporaneo ha il suo tipo dove
// nasce, t1: s33 = sub x, y: e' li' che si vede l'aritmetica esatta. Dal
// §3.140 il testo dice tutto, perche' vc lo rilegge (leggi.c).

const char* vc_ir_type_name(IrType t)
{
  static char buf[4][8];
  static int  next;
  char* s = buf[next];
  next = (next + 1) % 4;
  switch (t.kind)
  {
    case IK_U:    snprintf(s, sizeof buf[0], "u%d", t.bits); break;
    case IK_S:    snprintf(s, sizeof buf[0], "s%d", t.bits); break;
    case IK_PTR:  return "ptr";
    case IK_BOOL: return "bool";
    default:      return "?";
  }
  return s;
}

int vc_ir_fits(IrType t, __int128 v)
{
  __int128 one = 1;
  switch (t.kind)
  {
    case IK_U:    return v >= 0 && v < (one << t.bits);
    case IK_S:    return v >= -(one << (t.bits - 1)) && v < (one << (t.bits - 1));
    case IK_PTR:  return v >= 0 && v < (one << (8 * VC_PTR_SIZE));
    case IK_BOOL: return v == 0 || v == 1;
    default:      return 0;
  }
}

static const char* cmp_text(Cmp c)
{
  switch (c)
  {
    case CMP_EQ: return "==";
    case CMP_NE: return "!=";
    case CMP_LT: return "<";
    case CMP_LE: return "<=";
    case CMP_GT: return ">";
    default:     return ">=";
  }
}

// Una riga dell'IR si compone in un buffer, perche' il commento col tipo va
// in colonna dopo di lei.
typedef struct
{
  char s[256];
  int  n;
} Line;

static void put(Line* l, const char* fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  int k = vsnprintf(l->s + l->n, sizeof l->s - (size_t)l->n, fmt, ap);
  va_end(ap);
  if (k > 0) l->n += k;
  if (l->n >= (int)sizeof l->s) l->n = (int)sizeof l->s - 1;
}

// Una variabile col suo nome; se un'altra prima di lei ha lo stesso nome (due
// blocchi fratelli), col numero: i, i.2.
static void put_var(Line* l, const IrFunc* f, int n)
{
  int same = 0;
  for (int i = 0; i < n; ++i)
    if (strcmp(f->vars[i].name, f->vars[n].name) == 0) ++same;
  put(l, "%s", f->vars[n].name);
  if (same) put(l, ".%d", same + 1);
}

static void put_val(Line* l, const IrFunc* f, Val v)
{
  switch (v.kind)
  {
    case VA_TEMP:  put(l, "t%d", v.n); break;
    case VA_VAR:   put_var(l, f, v.n); break;
    case VA_CONST: put(l, "%llu", (unsigned long long)v.value); break;
  }
}

static void put_mem(Line* l, const IrFunc* f, const IrOp* o)
{
  put(l, "[");
  put_val(l, f, o->a);
  if (o->off) put(l, " + %d", o->off);
  put(l, "]");
}

// Il testo di un'istruzione (non un'etichetta), senza i due spazi in testa.
// Un temporaneo ha il tipo dove nasce (t1: s33 = ...), una variabile in
// testa alla funzione.
static void put_op(Line* l, const IrUnit* ir, const IrFunc* f, const IrOp* o)
{
  if (o->op == IR_FORALL)                       // forall i: u32 in [0, n)
  {
    put(l, "forall ");
    put_val(l, f, o->d);
    put(l, ": %s in [", vc_ir_type_name(f->vty[o->d.n]));
    put_val(l, f, o->a);
    put(l, ", ");
    put_val(l, f, o->b);
    put(l, ")");
    return;
  }
  if (o->d.kind != VA_CONST)                    // ha una destinazione
  {
    put_val(l, f, o->d);
    if (o->d.kind == VA_TEMP) put(l, ": %s", vc_ir_type_name(o->ty));
    put(l, " = ");
  }
  switch (o->op)
  {
    case IR_ADD:
    case IR_SUB:
    case IR_MUL:
      put(l, "%s ", o->op == IR_ADD ? "add" : o->op == IR_SUB ? "sub" : "mul");
      put_val(l, f, o->a);
      put(l, ", ");
      put_val(l, f, o->b);
      break;
    case IR_WRAP:
      put(l, "wrap.%s ", vc_ir_type_name(o->ty));
      put_val(l, f, o->a);
      break;
    case IR_SET:
      put(l, "set ");
      put_val(l, f, o->a);
      put(l, " %s ", cmp_text(o->cmp));
      put_val(l, f, o->b);
      break;
    case IR_MOV:
      put_val(l, f, o->a);
      break;
    case IR_JMP:
      put(l, "goto L%d", o->label);
      break;
    case IR_BR:
      put(l, "if ");
      put_val(l, f, o->a);
      put(l, " %s ", cmp_text(o->cmp));
      put_val(l, f, o->b);
      put(l, " goto L%d", o->label);
      break;
    case IR_CALL:
      put(l, "call %s(", ir->fname[o->callee]);
      for (int a = 0; a < o->nargs; ++a)
      {
        if (a) put(l, ", ");
        put_val(l, f, o->args[a]);
      }
      put(l, ")");
      break;
    case IR_RET:
      put(l, "ret ");
      put_val(l, f, o->a);
      break;
    case IR_RET_VOID:
      put(l, "ret");
      break;
    case IR_ADDR:
      put(l, "addr %s", ir->gname[o->sym]);
      break;
    case IR_LOAD:
      put(l, "load.%s ", vc_ir_type_name(o->ty));
      put_mem(l, f, o);
      break;
    case IR_STORE:
      put(l, "store.%s ", vc_ir_type_name(o->ty));
      put_mem(l, f, o);
      put(l, ", ");
      put_val(l, f, o->b);
      break;
    case IR_ENDFORALL:
      put(l, "endforall");
      break;
    case IR_ADDRLOCAL:
      put(l, "addrlocal %s", f->lname[o->sym]);
      break;
    case IR_ZERO:                               // zero [a], n
      put(l, "zero [");
      put_val(l, f, o->a);
      put(l, "], %d", o->off);
      break;
    case IR_COPY:                               // copy [a], [b], n
      put(l, "copy [");
      put_val(l, f, o->a);
      put(l, "], [");
      put_val(l, f, o->b);
      put(l, "], %d", o->off);
      break;
    case IR_LABEL:
    case IR_FORALL:
      break;
  }
}

void vc_ir_op_text(const IrUnit* ir, const IrFunc* f, const IrOp* o, char* out, int n)
{
  Line l = { "", 0 };
  if (o->op == IR_LABEL)
    put(&l, "L%d:", o->label);
  else
    put_op(&l, ir, f, o);
  snprintf(out, (size_t)n, "%s", l.s);
}

// La riga "var" delle variabili di scope (0 la funzione, k + 1 il giro del
// forall alla riga k), senza i parametri ne' l'indice, che il forall dichiara
// da se'. Nessuna, nessuna riga.
static void put_vars(FILE* out, const IrUnit* ir, const IrFunc* f, int scope, int depth)
{
  Line l = { "", 0 };
  put(&l, "  %*svar ", 2 * depth, "");
  int any = 0;
  for (int k = f->nparams; k < f->nvars; ++k)
  {
    if (f->vscope[k] != scope || f->vloc[k]) continue;   // in memoria: una local
    const IrOp* fa = scope ? &ir->op[f->first + scope - 1] : NULL;
    if (fa && fa->d.n == k) continue;
    if (any++) put(&l, ", ");
    put_var(&l, f, k);
    put(&l, ": %s", vc_ir_type_name(f->vty[k]));
  }
  if (any) fprintf(out, "%s\n", l.s);
}

void vc_print_ir(const IrUnit* ir, const char* origin, FILE* out)
{
  fprintf(out, "; l'IR di %s, generato da vc\n", origin);
  fprintf(out, "memoria: puntatore %d, u32 4, s32 4, allineamento 4\n", VC_PTR_SIZE);
  // le globali e le funzioni senza corpo: il lettore (§3.140) le vuole
  // dichiarate, e il backend nomina le esterne nell'ordine in cui sono qui
  for (int i = 0; i < ir->nglob; ++i)
    fprintf(out, "%sglobal %s: %d byte%s\n", ir->gdefined[i] ? "" : "extern ",
            ir->gname[i], ir->gsize[i], ir->gstatic[i] ? ", static" : "");
  for (int i = 0; i < ir->nfname; ++i)
  {
    if (ir->fbody[i]) continue;
    Line l = { "", 0 };
    put(&l, "extern func %s(", ir->fname[i]);
    for (int k = 0; k < ir->fnpar[i]; ++k)
      put(&l, "%s%s", k ? ", " : "", vc_ir_type_name(ir->fpar[i][k]));
    put(&l, ")");
    if (ir->fret[i].kind != IK_NONE) put(&l, ": %s", vc_ir_type_name(ir->fret[i]));
    fprintf(out, "%s\n", l.s);
  }
  for (int i = 0; i < ir->nfunc; ++i)
  {
    const IrFunc* f = &ir->func[i];
    Line l = { "", 0 };
    put(&l, "func %s(", f->name);
    for (int k = 0; k < f->nparams; ++k)
    {
      if (k) put(&l, ", ");
      if (f->vloc[k]) put(&l, "local ");   // un parametro in memoria (§3.146)
      put_var(&l, f, k);
      put(&l, ": %s", vc_ir_type_name(f->vty[k]));
    }
    put(&l, ")");
    if (f->ret.kind != IK_NONE) put(&l, ": %s", vc_ir_type_name(f->ret));
    fprintf(out, "\n%s\n", l.s);
    put_vars(out, ir, f, 0, 0);
    for (int k = 0; k < f->nlocals; ++k)    // le locali in memoria (§3.145)
    {
      int param = 0;                        // quella di un parametro e' nella firma
      for (int v = 0; v < f->nparams; ++v) param |= f->vloc[v] == k + 1;
      if (!param) fprintf(out, "  local %s: %d byte\n", f->lname[k], f->lsize[k]);
    }
    int depth = 0;                          // il corpo di un forall rientra di due
    for (int k = 0; k < f->nops; ++k)
    {
      const IrOp* o = &ir->op[f->first + k];
      if (o->op == IR_LABEL)
      {
        fprintf(out, "L%d:\n", o->label);
        continue;
      }
      if (o->op == IR_ENDFORALL && depth) --depth;
      l.n = 0;
      put(&l, "  %*s", 2 * depth, "");
      if (o->op == IR_FORALL) ++depth;
      put_op(&l, ir, f, o);
      fprintf(out, "%s\n", l.s);
      if (o->op == IR_FORALL) put_vars(out, ir, f, k + 1, depth);   // le var del giro
    }
    fprintf(out, "endfunc\n");
  }
}
