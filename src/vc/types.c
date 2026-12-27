// ---------------------------------------------------------------------------
//  types.c — la fase 2 di vc: i tipi (27/12/2026, §3.127; sint32 §3.128; le
//  chiamate §3.130). vc --check si ferma qui.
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
//    un valore va in una variabile (o in un return, o in un
//    argomento) del suo tipo                                       MISRA 10.3
//    si converte con (uint32) e (sint32), e solo fra loro due
//    il meno solo su sint32                                        MISRA 10.1
//
//  Quelle delle chiamate, decise il 27/12 (§3.130):
//
//    una chiamata per istruzione: da sola, o come valore intero di
//    un'inizializzazione, di un assegnamento, di un return, o come
//    condizione intera di if e while                               MISRA 13.2
//    il risultato non si ignora: (void)f(x) se e' voluto           MISRA 17.7
//    la ricorsione si rifiuta, anche indiretta (4.2). Fra file diversi vc
//    non la vede: e' una funzione esterna, e il suo corpo e' altrove
//
//  E due del C: una funzione che restituisce un valore non arriva in fondo
//  senza return (6.9.1, 6.8.6.4), e una void non ne restituisce. Il primo
//  controllo e' prudente: conta solo un return in fondo al blocco, o un
//  if/else con un return in fondo a tutti e due i rami. Un while non basta,
//  anche quando la condizione e' TRUE.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <stdio.h>
#include <string.h>

static const Unit* g_unit;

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
    case TY_BOOL:   return "boolean";
    default:        return "void";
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

static int check_value(const Func* f, Expr* e, Type want, const char* who,
                       const char* verb, int line, int top);

// Gli argomenti di una chiamata: quanti, e di che tipo.
static int check_call(const Func* f, Expr* e)
{
  const Func* g = &g_unit->func[e->callee];
  if (e->nargs != g->nparams)
    return vc_fail(e->line, "'%s' vuole %d argomenti, ne ha %d", g->name, g->nparams, e->nargs);
  for (int i = 0; i < e->nargs; ++i)
  {
    char verb[32];
    snprintf(verb, sizeof verb, "ha l'argomento %d", i + 1);
    if (check_value(f, e->args[i], g->vars[i].type, g->name, verb, e->line, 0)) return -1;
  }
  e->type = g->ret;
  return 0;
}

// `top`: e e' il valore intero di un'istruzione, il solo posto dove puo'
// stare una chiamata. Ogni sotto-espressione si controlla con top = 0.
static int check_expr(const Func* f, Expr* e, int top)
{
  switch (e->kind)
  {
    case EX_VAR:
      e->type = f->vars[e->var].type;
      return 0;
    case EX_CONST:
      return 0;                             // il tipo l'ha dato il parser
    case EX_CALL:
      if (!top)
        return vc_fail(e->line, "'%s(...)' dentro un'espressione: una chiamata sta da sola, "
                       "come istruzione, valore o condizione", g_unit->func[e->callee].name);
      if (check_call(f, e)) return -1;
      if (e->type == TY_VOID)
        return vc_fail(e->line, "'%s' e' void: non ha un valore", g_unit->func[e->callee].name);
      return 0;
    case EX_NOT:
      if (check_expr(f, e->l, 0)) return -1;
      if (e->l->type != TY_BOOL)
        return vc_fail(e->line, "'!' vuole un boolean: si confronta, per esempio %s == %s",
                       example(f, e->l), zero_of(e->l->type));
      e->type = TY_BOOL;
      return 0;
    case EX_NEG:
      if (check_expr(f, e->l, 0)) return -1;
      if (e->l->type == TY_BOOL)
        return vc_fail(e->line, "'-' su un boolean: non e' VC");
      if (e->l->type == TY_UINT32)
        return vc_fail(e->line, "'-' su un uint32: non e' VC (MISRA 10.1)");
      e->type = TY_SINT32;
      return 0;
    case EX_CAST:                           // e->type e' la destinazione
      if (check_expr(f, e->l, 0)) return -1;
      if (e->l->type == TY_BOOL)
        return vc_fail(e->line, "'(%s)' su un boolean: un boolean non diventa un numero",
                       vc_type_name(e->type));
      if (e->type == TY_BOOL)
        return vc_fail(e->line, "'(boolean)': si converte solo fra uint32 e sint32");
      return 0;
    default:
      break;
  }
  if (check_expr(f, e->l, 0) || check_expr(f, e->r, 0)) return -1;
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

// Un valore che va in una variabile, in un return o in un argomento, di tipo
// `want`. `who` e `verb` lo nominano nel messaggio: "'ok' e' boolean",
// "'f' restituisce boolean", "'g' ha l'argomento 1 uint32". `top` come in
// check_expr: il valore di una variabile o di un return puo' essere una
// chiamata, un argomento no.
static int check_value(const Func* f, Expr* e, Type want, const char* who,
                       const char* verb, int line, int top)
{
  if (check_expr(f, e, top)) return -1;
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
  if (check_expr(f, e, 1)) return -1;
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
        if (check_value(f, s->e, v->type, v->name, "e'", s->line, 1)) return -1;
        break;
      }
      case ST_RETURN:
        if (f->ret == TY_VOID && s->e)
          return vc_fail(s->line, "'%s' e' void: il return non ha valore", f->name);
        if (f->ret != TY_VOID && !s->e)
          return vc_fail(s->line, "'%s' restituisce %s: il return vuole un valore",
                         f->name, vc_type_name(f->ret));
        if (s->e && check_value(f, s->e, f->ret, f->name, "restituisce", s->line, 1))
          return -1;
        break;
      case ST_CALL:
        if (check_call(f, s->e)) return -1;
        if (s->e->type != TY_VOID && !s->discard)
          return vc_fail(s->line, "il valore di '%s' non e' usato: si scrive (void)%s(...) "
                         "(MISRA 17.7)", g_unit->func[s->e->callee].name,
                         g_unit->func[s->e->callee].name);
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

// --- la ricorsione ----------------------------------------------------------
//
// Una visita in profondita' del grafo delle chiamate, a partire da ogni
// funzione col corpo: una chiamata verso una funzione ancora sulla pila
// chiude un ciclo. Le funzioni esterne non hanno corpo, e la visita si ferma.

static int g_state[VC_MAX_FUNC];        // 0 mai vista, 1 sulla pila, 2 finita
static int g_path[VC_MAX_FUNC];
static int g_depth;

static int visit_func(int fi);

static int visit_expr(const Expr* e)
{
  if (e == NULL) return 0;
  if (e->kind == EX_CALL)
  {
    for (int i = 0; i < e->nargs; ++i)
      if (visit_expr(e->args[i])) return -1;
    int g = e->callee;
    if (g_state[g] == 1)
    {
      char ciclo[512] = "";
      int from = 0;
      while (g_path[from] != g) ++from;
      for (int i = from; i < g_depth; ++i)
      {
        strncat(ciclo, g_unit->func[g_path[i]].name, sizeof ciclo - strlen(ciclo) - 1);
        strncat(ciclo, " -> ", sizeof ciclo - strlen(ciclo) - 1);
      }
      strncat(ciclo, g_unit->func[g].name, sizeof ciclo - strlen(ciclo) - 1);
      return vc_fail(e->line, "la chiamata a '%s' chiude un ciclo: %s, e la ricorsione "
                     "non e' VC (docs/proposta-vc.md, 4.2)", g_unit->func[g].name, ciclo);
    }
    if (g_state[g] == 0 && g_unit->func[g].has_body && visit_func(g)) return -1;
    return 0;
  }
  return visit_expr(e->l) || visit_expr(e->r) ? -1 : 0;
}

static int visit_stmts(const Stmt* s)
{
  for (; s != NULL; s = s->next)
    if (visit_expr(s->e) || visit_stmts(s->body) || visit_stmts(s->els)) return -1;
  return 0;
}

static int visit_func(int fi)
{
  g_state[fi] = 1;
  g_path[g_depth++] = fi;
  if (visit_stmts(g_unit->func[fi].body)) return -1;
  --g_depth;
  g_state[fi] = 2;
  return 0;
}

int vc_types(Unit* u)
{
  g_unit = u;
  for (int i = 0; i < u->nfunc; ++i)
  {
    Func* f = &u->func[i];
    if (!f->has_body) continue;
    if (check_stmts(f, f->body)) return -1;
    if (f->ret != TY_VOID && !ends_with_return(f->body))
      return vc_fail(f->end_line, "'%s' puo' arrivare in fondo senza return", f->name);
  }
  memset(g_state, 0, sizeof g_state);
  g_depth = 0;
  for (int i = 0; i < u->nfunc; ++i)
    if (u->func[i].has_body && g_state[i] == 0 && visit_func(i)) return -1;
  return 0;
}
