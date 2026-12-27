// ---------------------------------------------------------------------------
//  lower.c — la fase 3 di vc: dall'albero all'IR (27/12/2026, §3.126; i
//  salti §3.127; sint32 §3.128).
//
//  Qui vivono le regole del C, non quelle della macchina. Un conto a 32 bit
//  si riporta a 32 bit dopo ogni operazione (la regola 16 di §3.118). L'IR
//  lavora su registri piu' larghi di 32 bit -- la misura e' del backend --
//  quindi ogni + e ogni - e' seguito da un zext32 (uint32) o da un sext32
//  (sint32, che trabocca modulo 2^32 come gcc -fwrapv):
//
//      a + 1u    ->    t1 = add a, 1           s - 1    ->    t1 = sub s, 1
//                      t2 = zext32 t1                         t2 = sext32 t1
//
//  Un parametro arriva gia' riportato a 32 bit -- uint32 esteso con zeri,
//  sint32 col segno: lo garantisce chi chiama, come qui lo garantisce il
//  valore restituito. Un boolean vale 0 o 1.
//
//  -x e' 0 - x, poi sext32. Le conversioni (uint32) e (sint32) non hanno
//  un'operazione propria: sono un zext32 o un sext32. (sint32) di un uint32
//  oltre 0x7FFFFFFF da' il valore modulo 2^32, come gcc (deciso il 27/12,
//  §3.128: il C lo lascia all'implementazione, 6.3.1.3).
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
//
//      while (x != y) { ... }  ->  L1:
//                                  if x == y goto L2
//                                  ...
//                                  goto L1
//                                  L2:
// ---------------------------------------------------------------------------
#include "vc.h"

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

static int emit_mov(Lower* c, Val d, Val a, int line)
{
  IrOp* o = emit(c, IR_MOV, line);
  if (!o) return -1;
  o->d = d;
  o->a = a;
  return 0;
}

static int is_compare(ExprKind k)
{
  return k == EX_EQ || k == EX_NE || k == EX_LT || k == EX_LE || k == EX_GT || k == EX_GE;
}

// Il confronto di e: col segno se gli operandi sono sint32 (types.c li vuole
// dello stesso tipo).
static Cmp cmp_of(const Expr* e)
{
  int s = e->l->type == TY_SINT32;
  switch (e->kind)
  {
    case EX_EQ: return CMP_EQ;
    case EX_NE: return CMP_NE;
    case EX_LT: return s ? CMP_SLT : CMP_ULT;
    case EX_LE: return s ? CMP_SLE : CMP_ULE;
    case EX_GT: return s ? CMP_SGT : CMP_UGT;
    default:    return s ? CMP_SGE : CMP_UGE;
  }
}

static Cmp negate(Cmp c)
{
  switch (c)
  {
    case CMP_EQ:  return CMP_NE;
    case CMP_NE:  return CMP_EQ;
    case CMP_ULT: return CMP_UGE;
    case CMP_UGE: return CMP_ULT;
    case CMP_UGT: return CMP_ULE;
    case CMP_ULE: return CMP_UGT;
    case CMP_SLT: return CMP_SGE;
    case CMP_SGE: return CMP_SLT;
    case CMP_SGT: return CMP_SLE;
    default:      return CMP_SGT;
  }
}

static int lower_branch(Lower* c, const Expr* e, int when, int label);
static int lower_value(Lower* c, const Expr* e, Val* out);

// Gli argomenti, poi la chiamata; *out e' l'operazione, perche' chi chiama
// ne scelga la destinazione (nessuna, per void o per (void)f(x)).
static int lower_call(Lower* c, const Expr* e, IrOp** out)
{
  Val args[VC_MAX_PARAM];
  for (int i = 0; i < e->nargs; ++i)
    if (lower_value(c, e->args[i], &args[i])) return -1;
  IrOp* o = emit(c, IR_CALL, e->line);
  if (!o) return -1;
  o->callee = e->callee;
  o->nargs  = e->nargs;
  for (int i = 0; i < e->nargs; ++i) o->args[i] = args[i];
  *out = o;
  return 0;
}

// Riporta a 32 bit un valore di tipo `type`: zext32 per uint32, sext32 per
// sint32.
static int extend(Lower* c, Type type, Val a, int line, Val* out)
{
  IrOp* z = emit(c, type == TY_SINT32 ? IR_SEXT32 : IR_ZEXT32, line);
  if (!z) return -1;
  z->d = temp(++c->f->ntemps);
  z->a = a;
  *out = z->d;
  return 0;
}

static int lower_value(Lower* c, const Expr* e, Val* out)
{
  switch (e->kind)
  {
    case EX_VAR:
      out->kind = VA_VAR; out->n = e->var; out->value = 0;
      return 0;
    case EX_CONST:
      *out = konst(e->value);
      return 0;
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
      o->d = temp(++c->f->ntemps);
      o->a = a;
      o->b = b;
      return extend(c, e->type, o->d, e->line, out);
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
      if (e->type == e->l->type)
      {
        *out = a;
        return 0;
      }
      return extend(c, e->type, a, e->line, out);
    }
    case EX_NOT:
    {
      Val a = g_none;
      if (lower_value(c, e->l, &a)) return -1;
      IrOp* o = emit(c, IR_SET, e->line);
      if (!o) return -1;
      o->d   = temp(++c->f->ntemps);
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
      if (lower_branch(c, e, 0, lf)) return -1;
      if (emit_mov(c, t, konst(1), e->line) || emit_jmp(c, lend, e->line)) return -1;
      if (emit_label(c, lf, e->line) || emit_mov(c, t, konst(0), e->line)) return -1;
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
  IrOp* o = emit(c, IR_SET, e->line);
  if (!o) return -1;
  o->d   = temp(++c->f->ntemps);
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
  IrOp* o = emit(c, IR_BR, e->line);
  if (!o) return -1;
  o->cmp   = when ? cmp_of(e) : negate(cmp_of(e));
  o->a     = a;
  o->b     = b;
  o->label = label;
  return 0;
}

static int lower_stmts(Lower* c, const Stmt* s)
{
  for (; s != NULL; s = s->next)
  {
    switch (s->kind)
    {
      case ST_DECL:
      case ST_ASSIGN:
      {
        Val v = g_none, d = { VA_VAR, s->var, 0 };
        if (lower_value(c, s->e, &v) || emit_mov(c, d, v, s->line)) return -1;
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

int vc_lower(const Unit* u, IrUnit* ir)
{
  ir->nfunc   = 0;
  ir->nops    = 0;
  ir->nlabels = 0;
  ir->nfname  = u->nfunc;
  for (int i = 0; i < u->nfunc; ++i)
  {
    memcpy(ir->fname[i], u->func[i].name, VC_NAME);
    ir->fbody[i] = u->func[i].has_body;
  }
  for (int i = 0; i < u->nfunc; ++i)
  {
    const Func* src = &u->func[i];
    if (!src->has_body) continue;           // esterna: la nomina chi la chiama
    IrFunc* f = &ir->func[ir->nfunc++];
    memset(f, 0, sizeof *f);
    memcpy(f->name, src->name, VC_NAME);
    f->nparams = src->nparams;
    f->nvars   = src->nvars;
    memcpy(f->vars, src->vars, sizeof f->vars);
    f->first = ir->nops;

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

static const char* cmp_text(Cmp c)
{
  switch (c)
  {
    case CMP_EQ:  return "==";
    case CMP_NE:  return "!=";
    case CMP_ULT: return "<u";
    case CMP_ULE: return "<=u";
    case CMP_UGT: return ">u";
    case CMP_UGE: return ">=u";
    case CMP_SLT: return "<s";
    case CMP_SLE: return "<=s";
    case CMP_SGT: return ">s";
    default:      return ">=s";
  }
}

// Una variabile col suo nome; se un'altra prima di lei ha lo stesso nome (due
// blocchi fratelli), col numero: i, i.2.
static void print_val(const IrFunc* f, Val v, FILE* out)
{
  switch (v.kind)
  {
    case VA_TEMP:
      fprintf(out, "t%d", v.n);
      break;
    case VA_VAR:
    {
      int same = 0;
      for (int i = 0; i < v.n; ++i)
        if (strcmp(f->vars[i].name, f->vars[v.n].name) == 0) ++same;
      fprintf(out, "%s", f->vars[v.n].name);
      if (same) fprintf(out, ".%d", same + 1);
      break;
    }
    case VA_CONST:
      fprintf(out, "%llu", (unsigned long long)v.value);
      break;
  }
}

void vc_print_ir(const IrUnit* ir, const char* origin, FILE* out)
{
  fprintf(out, "; l'IR di %s, generato da vc\n", origin);
  for (int i = 0; i < ir->nfunc; ++i)
  {
    const IrFunc* f = &ir->func[i];
    fprintf(out, "\nfunc %s(", f->name);
    for (int k = 0; k < f->nparams; ++k)
      fprintf(out, "%s%s", k ? ", " : "", f->vars[k].name);
    fprintf(out, ")\n");
    for (int k = 0; k < f->nops; ++k)
    {
      const IrOp* o = &ir->op[f->first + k];
      if (o->op == IR_LABEL)
      {
        fprintf(out, "L%d:\n", o->label);
        continue;
      }
      fprintf(out, "  ");
      if (o->d.kind != VA_CONST)                    // ha una destinazione
      {
        print_val(f, o->d, out);
        fprintf(out, " = ");
      }
      switch (o->op)
      {
        case IR_ADD:
        case IR_SUB:
          fprintf(out, "%s ", o->op == IR_ADD ? "add" : "sub");
          print_val(f, o->a, out);
          fprintf(out, ", ");
          print_val(f, o->b, out);
          break;
        case IR_ZEXT32:
        case IR_SEXT32:
          fprintf(out, "%s ", o->op == IR_ZEXT32 ? "zext32" : "sext32");
          print_val(f, o->a, out);
          break;
        case IR_SET:
          print_val(f, o->a, out);
          fprintf(out, " %s ", cmp_text(o->cmp));
          print_val(f, o->b, out);
          break;
        case IR_MOV:
          print_val(f, o->a, out);
          break;
        case IR_JMP:
          fprintf(out, "goto L%d", o->label);
          break;
        case IR_BR:
          fprintf(out, "if ");
          print_val(f, o->a, out);
          fprintf(out, " %s ", cmp_text(o->cmp));
          print_val(f, o->b, out);
          fprintf(out, " goto L%d", o->label);
          break;
        case IR_CALL:
          fprintf(out, "call %s(", ir->fname[o->callee]);
          for (int i = 0; i < o->nargs; ++i)
          {
            if (i) fprintf(out, ", ");
            print_val(f, o->args[i], out);
          }
          fprintf(out, ")");
          break;
        case IR_RET:
          fprintf(out, "ret ");
          print_val(f, o->a, out);
          break;
        case IR_RET_VOID:
          fprintf(out, "ret");
          break;
        case IR_LABEL:
          break;
      }
      fprintf(out, "\n");
    }
    fprintf(out, "endfunc\n");
  }
}
