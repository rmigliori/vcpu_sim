// ---------------------------------------------------------------------------
//  types.c — la fase 2 di vc: i tipi (27/12/2026, §3.127; sint32 §3.128).
//  vc --check si ferma qui.
//
//  Le regole della sezione 3 di docs/proposta-vc.md, gia' decise:
//
//    la condizione di if e while e' boolean        if (n) e' rifiutato
//    in un boolean vanno solo confronti, && || !, TRUE e FALSE
//                                                  boolean ok = 5u e' rifiutato
//    niente aritmetica sui boolean                 ok + 1u e' rifiutato
//
//  Quelle di sint32, decise il 27/12 (§3.128). Il C converte in silenzio un
//  int in unsigned quando li si mescola (-1 < 1u e' falso): VC no.
//
//    i due operandi di + - e dei confronti hanno lo stesso tipo   MISRA 10.4
//    un valore va in una variabile (o in un return) del suo tipo  MISRA 10.3
//    si converte con (uint32) e (sint32), e solo fra loro due
//    il meno solo su sint32                                        MISRA 10.1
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
    case EX_NEG: return "-";
    default:     return "?";
  }
}

const char* vc_type_name(Type t)
{
  switch (t)
  {
    case TY_UINT32: return "uint32";
    case TY_SINT32: return "sint32";
    default:        return "boolean";
  }
}

// Lo zero di un tipo intero, come si scrive: 0u o 0.
static const char* zero_of(Type t)
{
  return t == TY_SINT32 ? "0" : "0u";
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
        return vc_fail(e->line, "'!' vuole un boolean: si confronta, per esempio %s == %s",
                       example(f, e->l), zero_of(e->l->type));
      e->type = TY_BOOL;
      return 0;
    case EX_NEG:
      if (check_expr(f, e->l)) return -1;
      if (e->l->type == TY_BOOL)
        return vc_fail(e->line, "'-' su un boolean: non e' VC");
      if (e->l->type == TY_UINT32)
        return vc_fail(e->line, "'-' su un uint32: non e' VC (MISRA 10.1)");
      e->type = TY_SINT32;
      return 0;
    case EX_CAST:                           // e->type e' la destinazione
      if (check_expr(f, e->l)) return -1;
      if (e->l->type == TY_BOOL)
        return vc_fail(e->line, "'(%s)' su un boolean: un boolean non diventa un numero",
                       vc_type_name(e->type));
      if (e->type == TY_BOOL)
        return vc_fail(e->line, "'(boolean)': si converte solo fra uint32 e sint32");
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
      if (a != b)
        return vc_fail(e->line, "'%s' fra un %s e un %s: si converte con (uint32) o (sint32)",
                       op_name(e->kind), vc_type_name(a), vc_type_name(b));
      e->type = (e->kind == EX_ADD || e->kind == EX_SUB) ? a : TY_BOOL;
      return 0;
    case EX_EQ: case EX_NE:
      if (a != b && a != TY_BOOL && b != TY_BOOL)
        return vc_fail(e->line, "'%s' fra un %s e un %s: si converte con (uint32) o (sint32)",
                       op_name(e->kind), vc_type_name(a), vc_type_name(b));
      if (a != b)
        return vc_fail(e->line, "'%s' fra un %s e un %s", op_name(e->kind),
                       vc_type_name(a), vc_type_name(b));
      e->type = TY_BOOL;
      return 0;
    case EX_AND: case EX_OR:
      if (a != TY_BOOL || b != TY_BOOL)
      {
        const Expr* x = a != TY_BOOL ? e->l : e->r;
        return vc_fail(e->line, "'%s' vuole due boolean: si confronta, per esempio %s != %s",
                       op_name(e->kind), example(f, x), zero_of(x->type));
      }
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
  if (e->type == TY_BOOL)
    return vc_fail(line, "'%s' %s %s: un boolean non diventa un numero", who, verb,
                   vc_type_name(want));
  // un uint32 dove serve un sint32, o il contrario. Per una costante che
  // sta in tutti e due i tipi si dice come si scrive.
  if (e->kind == EX_CONST && e->value <= 0x7FFFFFFFu)
    return vc_fail(line, "'%s' %s %s e il valore e' %s: la costante si scrive %llu%s",
                   who, verb, vc_type_name(want), vc_type_name(e->type),
                   (unsigned long long)e->value, want == TY_UINT32 ? "u" : "");
  return vc_fail(line, "'%s' %s %s e il valore e' %s: si converte con (%s)",
                 who, verb, vc_type_name(want), vc_type_name(e->type), vc_type_name(want));
}

static int check_cond(const Func* f, Expr* e, const char* what, int line)
{
  if (check_expr(f, e)) return -1;
  if (e->type != TY_BOOL)
    return vc_fail(line, "la condizione di '%s' non e' boolean: si confronta, per esempio %s != %s",
                   what, example(f, e), zero_of(e->type));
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
