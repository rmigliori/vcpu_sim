// ---------------------------------------------------------------------------
//  lower.c — la fase 3 di vc: dall'albero all'IR (27/12/2026, §3.126; i
//  salti §3.127).
//
//  Qui vivono le regole del C, non quelle della macchina. Un conto su uint32
//  si riporta a 32 bit dopo ogni operazione (la regola 16 di §3.118). L'IR
//  lavora su registri piu' larghi di 32 bit -- la misura e' del backend --
//  quindi ogni + e ogni - e' seguito da un zext32:
//
//      a + 1u    ->    t1 = add a, 1
//                      t2 = zext32 t1
//
//  Un parametro uint32 arriva gia' riportato a 32 bit: lo garantisce chi
//  chiama, come qui lo garantisce il valore restituito. Un boolean vale 0 o 1.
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

// Oggi gli interi sono tutti uint32: i confronti sono senza segno.
static Cmp cmp_of(ExprKind k)
{
  switch (k)
  {
    case EX_EQ: return CMP_EQ;
    case EX_NE: return CMP_NE;
    case EX_LT: return CMP_ULT;
    case EX_LE: return CMP_ULE;
    case EX_GT: return CMP_UGT;
    default:    return CMP_UGE;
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
    default:      return CMP_UGT;
  }
}

static int lower_branch(Lower* c, const Expr* e, int when, int label);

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
    {
      Val a = g_none, b = g_none;
      if (lower_value(c, e->l, &a) || lower_value(c, e->r, &b)) return -1;
      IrOp* o = emit(c, e->kind == EX_ADD ? IR_ADD : IR_SUB, e->line);
      if (!o) return -1;
      o->d = temp(++c->f->ntemps);
      o->a = a;
      o->b = b;
      IrOp* z = emit(c, IR_ZEXT32, e->line);
      if (!z) return -1;
      z->d = temp(++c->f->ntemps);
      z->a = o->d;
      *out = z->d;
      return 0;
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
  o->cmp = cmp_of(e->kind);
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
  o->cmp   = when ? cmp_of(e->kind) : negate(cmp_of(e->kind));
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
        Val v = g_none;
        if (lower_value(c, s->e, &v)) return -1;
        IrOp* o = emit(c, IR_RET, s->line);
        if (!o) return -1;
        o->a = v;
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
  for (int i = 0; i < u->nfunc; ++i)
  {
    const Func* src = &u->func[i];
    IrFunc* f = &ir->func[ir->nfunc++];
    memset(f, 0, sizeof *f);
    memcpy(f->name, src->name, VC_NAME);
    f->nparams = src->nparams;
    f->nvars   = src->nvars;
    memcpy(f->vars, src->vars, sizeof f->vars);
    f->first = ir->nops;

    Lower c = { ir, f };
    if (lower_stmts(&c, src->body)) return -1;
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
    default:      return ">=u";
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
      if (o->op != IR_JMP && o->op != IR_BR && o->op != IR_RET)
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
          fprintf(out, "zext32 ");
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
        case IR_RET:
          fprintf(out, "ret ");
          print_val(f, o->a, out);
          break;
        case IR_LABEL:
          break;
      }
      fprintf(out, "\n");
    }
    fprintf(out, "endfunc\n");
  }
}
