// ---------------------------------------------------------------------------
//  types.c — la fase 2 di vc: i tipi (27/12/2026, §3.127). vc --check si
//  ferma qui.
//
//  Le regole della sezione 3 di docs/proposta-vc.md che il secondo passo
//  tocca, gia' decise:
//
//    la condizione di if e while e' boolean        if (n) e' rifiutato
//    in un boolean vanno solo confronti, && || !, TRUE e FALSE
//                                                  boolean ok = 5u e' rifiutato
//    niente aritmetica sui boolean                 ok + 1u e' rifiutato
//
//  E una del C (6.9.1, 6.8.6.4): una funzione che restituisce un valore non
//  arriva in fondo senza return. Il controllo e' prudente: conta solo un
//  return in fondo al blocco, o un if/else con un return in fondo a tutti e
//  due i rami. Un while non basta, anche quando la condizione e' TRUE.
// ---------------------------------------------------------------------------
#include "vc.h"

static const char* op_name(ExprKind k)
{
  switch (k)
  {
    case EX_ADD: return "+";
    case EX_SUB: return "-";
    case EX_EQ:  return "==";
    case EX_NE:  return "!=";
    case EX_LT:  return "<";
    case EX_LE:  return "<=";
    case EX_GT:  return ">";
    case EX_GE:  return ">=";
    case EX_AND: return "&&";
    case EX_OR:  return "||";
    case EX_NOT: return "!";
    default:     return "?";
  }
}

static const char* type_name(Type t)
{
  return t == TY_BOOL ? "boolean" : "uint32";
}

// Il nome da mettere nell'esempio di un messaggio: la variabile, se e' una.
static const char* example(const Func* f, const Expr* e)
{
  return e->kind == EX_VAR ? f->vars[e->var].name : "x";
}

static int check_expr(const Func* f, Expr* e)
{
  switch (e->kind)
  {
    case EX_VAR:
      e->type = f->vars[e->var].type;
      return 0;
    case EX_CONST:
      return 0;                             // il tipo l'ha dato il parser
    case EX_NOT:
      if (check_expr(f, e->l)) return -1;
      if (e->l->type != TY_BOOL)
        return vc_fail(e->line, "'!' vuole un boolean: si confronta, per esempio %s == 0u",
                       example(f, e->l));
      e->type = TY_BOOL;
      return 0;
    default:
      break;
  }
  if (check_expr(f, e->l) || check_expr(f, e->r)) return -1;
  Type a = e->l->type, b = e->r->type;
  switch (e->kind)
  {
    case EX_ADD: case EX_SUB:
    case EX_LT: case EX_LE: case EX_GT: case EX_GE:
      if (a == TY_BOOL || b == TY_BOOL)
        return vc_fail(e->line, "'%s' su un boolean: non e' VC", op_name(e->kind));
      e->type = (e->kind == EX_ADD || e->kind == EX_SUB) ? TY_UINT32 : TY_BOOL;
      return 0;
    case EX_EQ: case EX_NE:
      if (a != b)
        return vc_fail(e->line, "'%s' fra un %s e un %s", op_name(e->kind),
                       type_name(a), type_name(b));
      e->type = TY_BOOL;
      return 0;
    case EX_AND: case EX_OR:
      if (a != TY_BOOL || b != TY_BOOL)
        return vc_fail(e->line, "'%s' vuole due boolean: si confronta, per esempio %s != 0u",
                       op_name(e->kind), example(f, a != TY_BOOL ? e->l : e->r));
      e->type = TY_BOOL;
      return 0;
    default:
      return vc_fail(e->line, "types: espressione sconosciuta (%d)", (int)e->kind);
  }
}

// Un valore che va in una variabile, o che si restituisce, di tipo `want`.
// `who` lo nomina nel messaggio: "'ok' e' boolean", "'f' restituisce boolean".
static int check_value(const Func* f, Expr* e, Type want, const char* who,
                       const char* verb, int line)
{
  if (check_expr(f, e)) return -1;
  if (e->type == want) return 0;
  if (want == TY_BOOL)
    return vc_fail(line, "'%s' %s boolean: ci vanno solo confronti, && || !, TRUE e FALSE",
                   who, verb);
  return vc_fail(line, "'%s' %s %s: un boolean non diventa un numero", who, verb,
                 type_name(want));
}

static int check_cond(const Func* f, Expr* e, const char* what, int line)
{
  if (check_expr(f, e)) return -1;
  if (e->type != TY_BOOL)
    return vc_fail(line, "la condizione di '%s' non e' boolean: si confronta, per esempio %s != 0u",
                   what, example(f, e));
  return 0;
}

static int check_stmts(const Func* f, Stmt* s)
{
  for (; s != NULL; s = s->next)
  {
    switch (s->kind)
    {
      case ST_DECL:
      case ST_ASSIGN:
      {
        const Var* v = &f->vars[s->var];
        if (check_value(f, s->e, v->type, v->name, "e'", s->line)) return -1;
        break;
      }
      case ST_RETURN:
        if (check_value(f, s->e, f->ret, f->name, "restituisce", s->line)) return -1;
        break;
      case ST_IF:
        if (check_cond(f, s->e, "if", s->line)) return -1;
        if (check_stmts(f, s->body) || check_stmts(f, s->els)) return -1;
        break;
      case ST_WHILE:
        if (check_cond(f, s->e, "while", s->line)) return -1;
        if (check_stmts(f, s->body)) return -1;
        break;
    }
  }
  return 0;
}

static int ends_with_return(const Stmt* s)
{
  if (s == NULL) return 0;
  while (s->next != NULL) s = s->next;
  if (s->kind == ST_RETURN) return 1;
  if (s->kind == ST_IF && s->els != NULL)
    return ends_with_return(s->body) && ends_with_return(s->els);
  return 0;
}

int vc_types(Unit* u)
{
  for (int i = 0; i < u->nfunc; ++i)
  {
    Func* f = &u->func[i];
    if (check_stmts(f, f->body)) return -1;
    if (!ends_with_return(f->body))
      return vc_fail(f->end_line, "'%s' puo' arrivare in fondo senza return", f->name);
  }
  return 0;
}
