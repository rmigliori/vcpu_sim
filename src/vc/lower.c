// ---------------------------------------------------------------------------
//  lower.c — la fase 3 di vc: dall'albero all'IR (27/12/2026, §3.126).
//
//  Qui vivono le regole del C, non quelle della macchina. Nel primo passo una
//  sola: un conto su uint32 si riporta a 32 bit dopo ogni operazione (la
//  regola 16 di §3.118). L'IR lavora su registri piu' larghi di 32 bit -- la
//  misura e' del backend -- quindi ogni + e ogni - e' seguito da un zext32:
//
//      a + 1u    ->    t1 = add a, 1
//                      t2 = zext32 t1
//
//  Un parametro uint32 arriva gia' riportato a 32 bit: lo garantisce chi
//  chiama, come qui lo garantisce il valore restituito.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

typedef struct
{
  IrUnit* ir;
  IrFunc* f;
} Lower;

static int emit(Lower* c, IrOpKind op, int dst, Val a, Val b, int line)
{
  if (c->ir->nops >= VC_MAX_IR)
    return vc_fail(line, "troppe operazioni nell'IR (il tetto e' %d)", VC_MAX_IR);
  IrOp* o = &c->ir->op[c->ir->nops++];
  o->op   = op;
  o->dst  = dst;
  o->a    = a;
  o->b    = b;
  o->line = line;
  ++c->f->nops;
  return 0;
}

static Val temp(int n)
{
  Val v = { VA_TEMP, n, 0 };
  return v;
}

static int lower_expr(Lower* c, const Expr* e, Val* out)
{
  Val none = { VA_CONST, 0, 0 };
  switch (e->kind)
  {
    case EX_PARAM:
      out->kind = VA_PARAM; out->n = e->param; out->value = 0;
      return 0;
    case EX_CONST:
      out->kind = VA_CONST; out->n = 0; out->value = e->value;
      return 0;
    case EX_ADD:
    case EX_SUB:
    {
      Val a = none, b = none;
      if (lower_expr(c, e->l, &a) || lower_expr(c, e->r, &b)) return -1;
      int t = ++c->f->ntemps;
      if (emit(c, e->kind == EX_ADD ? IR_ADD : IR_SUB, t, a, b, e->line)) return -1;
      int z = ++c->f->ntemps;
      if (emit(c, IR_ZEXT32, z, temp(t), none, e->line)) return -1;
      *out = temp(z);
      return 0;
    }
  }
  return vc_fail(e->line, "lower: espressione sconosciuta (%d)", (int)e->kind);
}

int vc_lower(const Unit* u, IrUnit* ir)
{
  ir->nfunc = 0;
  ir->nops  = 0;
  for (int i = 0; i < u->nfunc; ++i)
  {
    const Func* src = &u->func[i];
    IrFunc* f = &ir->func[ir->nfunc++];
    memset(f, 0, sizeof *f);
    memcpy(f->name, src->name, VC_NAME);
    f->nparams = src->nparams;
    memcpy(f->params, src->params, sizeof f->params);
    f->first = ir->nops;

    Lower c = { ir, f };
    Val v, none = { VA_CONST, 0, 0 };
    if (lower_expr(&c, src->ret, &v)) return -1;
    if (emit(&c, IR_RET, 0, v, none, src->ret->line)) return -1;
  }
  return 0;
}

// --- la stampa: vc --emit-ir ------------------------------------------------

static void print_val(const IrFunc* f, Val v, FILE* out)
{
  switch (v.kind)
  {
    case VA_TEMP:  fprintf(out, "t%d", v.n); break;
    case VA_PARAM: fprintf(out, "%s", f->params[v.n]); break;
    case VA_CONST: fprintf(out, "%llu", (unsigned long long)v.value); break;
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
      fprintf(out, "%s%s", k ? ", " : "", f->params[k]);
    fprintf(out, ")\n");
    for (int k = 0; k < f->nops; ++k)
    {
      const IrOp* o = &ir->op[f->first + k];
      fprintf(out, "  ");
      switch (o->op)
      {
        case IR_ADD:
        case IR_SUB:
          fprintf(out, "t%d = %s ", o->dst, o->op == IR_ADD ? "add" : "sub");
          print_val(f, o->a, out);
          fprintf(out, ", ");
          print_val(f, o->b, out);
          break;
        case IR_ZEXT32:
          fprintf(out, "t%d = zext32 ", o->dst);
          print_val(f, o->a, out);
          break;
        case IR_RET:
          fprintf(out, "ret ");
          print_val(f, o->a, out);
          break;
      }
      fprintf(out, "\n");
    }
    fprintf(out, "endfunc\n");
  }
}
