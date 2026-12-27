// ---------------------------------------------------------------------------
//  parse.c — la fase 1 di vc, la sintassi: dai token all'albero
//  (27/12/2026, §3.126; il corpo delle funzioni §3.127).
//
//  Discesa ricorsiva. La grammatica:
//
//      unita'     := funzione* EOF
//      funzione   := tipo NOME '(' parametri ')' blocco
//      parametri  := 'void' | tipo NOME (',' tipo NOME)*          al massimo 4
//      tipo       := 'uint32' | 'sint32' | 'boolean'
//      blocco     := '{' istruzione* '}'
//      istruzione := tipo NOME '=' espr ';'                        la locale
//                  | NOME '=' espr ';'
//                  | 'if' '(' espr ')' blocco ('else' (blocco | if))?
//                  | 'while' '(' espr ')' blocco
//                  | 'return' espr ';'
//      espr       := o
//      o          := e ('||' e)*
//      e          := uguale ('&&' uguale)*
//      uguale     := relaz (('==' | '!=') relaz)*
//      relaz      := somma (('<' | '<=' | '>' | '>=') somma)*
//      somma      := unario (('+' | '-') unario)*
//      unario     := '!' unario | '-' unario | '(' tipo ')' unario | primario
//      primario   := NOME | COSTANTE | 'TRUE' | 'FALSE' | '(' espr ')'
//
//  Una COSTANTE senza suffisso e' sint32 e deve starci; con u e' uint32
//  (deciso il 27/12, §3.128: e' il C con int a 32 bit, e MISRA 7.2).
//
//  La precedenza e' quella del C. I tipi li controlla types.c: qui a < b < c
//  si legge, e la' si rifiuta.
//
//  LE REGOLE DECISE IL 27/12 (§3.127) che stanno nella sintassi:
//    le graffe obbligatorie dopo if, else e while          MISRA 15.6
//    una locale nasce con un valore                         MISRA 9.1
//    una locale non nasconde un nome visibile               MISRA 5.3
//    l'assegnamento e' un'istruzione, non un'espressione    MISRA 13.4
//
//  Un costrutto C che VC rifiuta per regola ha il suo messaggio; uno che VC
//  accettera' piu' avanti dice "non ancora in vc".
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

typedef struct
{
  const TokList* t;
  int            at;
  Unit*          u;
  Func*          f;
  int            active[VC_MAX_VARS];   // la variabile e' visibile qui
} Parser;

// I tipi del C che VC rifiuta per nome (docs/proposta-vc.md, sezione 3).
static const char* g_c_types[] = {
  "int", "long", "short", "unsigned", "signed", "double", NULL
};

// I tipi di VC che vc non ha ancora.
static const char* g_vc_types_later[] = {
  "uint8", "uint16", "uint64", "sint8", "sint16", "sint64",
  "float32", "char", "void", "float", NULL
};

// Cio' che resta fuori da VC (docs/proposta-vc.md, 4.2).
static const char* g_not_vc[] = {
  "goto", "switch", "union", "volatile", NULL
};

// Le parole chiave del C, e i nomi che vc conosce di suo: non sono nomi.
static const char* g_keywords[] = {
  "auto", "break", "case", "char", "const", "continue", "default", "do",
  "double", "else", "enum", "extern", "float", "for", "goto", "if", "inline",
  "int", "long", "register", "restrict", "return", "short", "signed",
  "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned",
  "void", "volatile", "while", "_Bool", "_Noreturn", "_Static_assert",
  "uint32", "sint32", "boolean", "TRUE", "FALSE", NULL
};

static int in_list(const char* s, const char** list)
{
  for (int i = 0; list[i] != NULL; ++i)
    if (strcmp(s, list[i]) == 0) return 1;
  return 0;
}

static const Tok* peek(Parser* p)
{
  return &p->t->tok[p->at];
}

static const Tok* peek2(Parser* p)
{
  const Tok* t = &p->t->tok[p->at];
  return t->kind == TK_EOF ? t : t + 1;
}

static const Tok* next(Parser* p)
{
  const Tok* t = &p->t->tok[p->at];
  if (t->kind != TK_EOF) ++p->at;
  return t;
}

static int is_punct(const Tok* t, const char* s)
{
  return t->kind == TK_PUNCT && strcmp(t->text, s) == 0;
}

static int is_ident(const Tok* t, const char* s)
{
  return t->kind == TK_IDENT && strcmp(t->text, s) == 0;
}

// Il token nei messaggi: il testo, o "la fine del file".
static const char* shown(const Tok* t)
{
  return t->kind == TK_EOF ? "la fine del file" : t->text;
}

static int expect(Parser* p, const char* s)
{
  const Tok* t = next(p);
  if (!is_punct(t, s))
    return vc_fail(t->line, "atteso '%s', trovato '%s'", s, shown(t));
  return 0;
}

// La fine di un'espressione: ci vuole `term`. Un '=' qui e' un assegnamento
// usato come valore; un altro operatore e' uno che vc non ha ancora (a * 2u).
static int expr_end(Parser* p, const char* term)
{
  const Tok* t = peek(p);
  if (is_punct(t, "="))
    return vc_fail(t->line, "'=': l'assegnamento e' un'istruzione, non un'espressione");
  if (is_punct(t, term))
  {
    next(p);
    return 0;
  }
  if (t->kind == TK_PUNCT && !is_punct(t, ";") && !is_punct(t, ")") &&
      !is_punct(t, "{") && !is_punct(t, "}"))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return vc_fail(t->line, "atteso '%s', trovato '%s'", term, shown(t));
}

static int is_type_name(const Tok* t)
{
  return t->kind == TK_IDENT &&
         (is_ident(t, "uint32") || is_ident(t, "sint32") || is_ident(t, "boolean") ||
          in_list(t->text, g_c_types) || in_list(t->text, g_vc_types_later));
}

static int parse_type(Parser* p, Type* out)
{
  const Tok* t = next(p);
  if (is_ident(t, "uint32"))  { *out = TY_UINT32; return 0; }
  if (is_ident(t, "sint32"))  { *out = TY_SINT32; return 0; }
  if (is_ident(t, "boolean")) { *out = TY_BOOL;   return 0; }
  if (t->kind == TK_IDENT && in_list(t->text, g_c_types))
    return vc_fail(t->line, "'%s' non e' un tipo di VC: si scrive uint32 o sint32", t->text);
  if (t->kind == TK_IDENT && in_list(t->text, g_vc_types_later))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return vc_fail(t->line, "atteso un tipo, trovato '%s'", shown(t));
}

// Un nome nuovo. _X e __x sono dell'implementazione (C11 7.1.3): vc ci fa le
// sue etichette, _L1 _L2..., e un programma C valido non li usa.
static int parse_name(Parser* p, const char* what, char out[VC_NAME], int* line)
{
  const Tok* t = next(p);
  if (t->kind != TK_IDENT || in_list(t->text, g_keywords) ||
      in_list(t->text, g_vc_types_later))
    return vc_fail(t->line, "atteso il nome %s, trovato '%s'", what, shown(t));
  if (t->text[0] == '_' && ((t->text[1] >= 'A' && t->text[1] <= 'Z') || t->text[1] == '_'))
    return vc_fail(t->line, "'%s': i nomi _X e __x sono riservati (C11 7.1.3)", t->text);
  memcpy(out, t->text, VC_NAME);
  if (line) *line = t->line;
  return 0;
}

static int find_var(Parser* p, const char* name)
{
  for (int i = p->f->nvars - 1; i >= 0; --i)
    if (p->active[i] && strcmp(p->f->vars[i].name, name) == 0) return i;
  return -1;
}

// Una variabile nuova, visibile da qui alla fine del suo blocco.
static int add_var(Parser* p, const char* name, Type type, int line, int is_param)
{
  Func* f = p->f;
  int old = find_var(p, name);
  if (old >= 0)
  {
    if (is_param)
      return vc_fail(line, "'%s': due parametri con lo stesso nome", name);
    return vc_fail(line, "'%s' nasconde %s della riga %d", name,
                   old < f->nparams ? "il parametro" : "la locale", f->vars[old].line);
  }
  if (f->nvars >= VC_MAX_VARS)
    return vc_fail(line, "'%s': troppe variabili (il tetto e' %d)", f->name, VC_MAX_VARS);
  Var* v = &f->vars[f->nvars];
  memcpy(v->name, name, VC_NAME);
  v->type = type;
  v->line = line;
  p->active[f->nvars] = 1;
  return f->nvars++;
}

static Expr* new_expr(Parser* p, ExprKind kind, int line)
{
  if (p->u->nexpr >= VC_MAX_EXPR)
  {
    vc_fail(line, "troppe espressioni (il tetto e' %d)", VC_MAX_EXPR);
    return NULL;
  }
  Expr* e = &p->u->pool[p->u->nexpr++];
  memset(e, 0, sizeof *e);
  e->kind = kind;
  e->line = line;
  return e;
}

static Stmt* new_stmt(Parser* p, StmtKind kind, int line)
{
  if (p->u->nstmt >= VC_MAX_STMT)
  {
    vc_fail(line, "troppe istruzioni (il tetto e' %d)", VC_MAX_STMT);
    return NULL;
  }
  Stmt* s = &p->u->stmts[p->u->nstmt++];
  memset(s, 0, sizeof *s);
  s->kind = kind;
  s->line = line;
  return s;
}

// --- le espressioni ---------------------------------------------------------

static Expr* parse_expr(Parser* p);

static Expr* parse_primary(Parser* p)
{
  const Tok* t = next(p);
  if (is_ident(t, "TRUE") || is_ident(t, "FALSE"))
  {
    Expr* e = new_expr(p, EX_CONST, t->line);
    if (!e) return NULL;
    e->type  = TY_BOOL;
    e->value = is_ident(t, "TRUE") ? 1u : 0u;
    return e;
  }
  if (t->kind == TK_IDENT)
  {
    if (is_punct(peek(p), "("))
    {
      vc_fail(t->line, "'%s(...)': le chiamate non sono ancora in vc", t->text);
      return NULL;
    }
    int v = find_var(p, t->text);
    if (v < 0)
    {
      vc_fail(t->line, "'%s' non e' dichiarato", t->text);
      return NULL;
    }
    Expr* e = new_expr(p, EX_VAR, t->line);
    if (e) e->var = v;
    return e;
  }
  if (t->kind == TK_NUM)
  {
    // Senza u la costante e' un int del C, cioe' un sint32; con u un uint32.
    // -1 e' il meno applicato a 1: una costante non e' mai negativa.
    if (t->has_u && t->value > 0xFFFFFFFFu)
    {
      vc_fail(t->line, "'%s' non sta in 32 bit", t->text);
      return NULL;
    }
    if (!t->has_u && t->value > 0x7FFFFFFFu)
    {
      vc_fail(t->line, "'%s' non sta in sint32: si scrive %su", t->text, t->text);
      return NULL;
    }
    Expr* e = new_expr(p, EX_CONST, t->line);
    if (!e) return NULL;
    e->type  = t->has_u ? TY_UINT32 : TY_SINT32;
    e->value = t->value;
    return e;
  }
  if (is_punct(t, "("))
  {
    Expr* e = parse_expr(p);
    if (!e || expr_end(p, ")")) return NULL;
    return e;
  }
  if (t->kind == TK_EOF)
    vc_fail(t->line, "attesa un'espressione, trovata la fine del file");
  else
    vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return NULL;
}

// ! e - si applicano a un unario, come la conversione (C11 6.5.3, 6.5.4).
static Expr* parse_unary(Parser* p)
{
  const Tok* t = peek(p);
  Type to = TY_UINT32;
  ExprKind kind;
  if (is_punct(t, "!"))      kind = EX_NOT;
  else if (is_punct(t, "-")) kind = EX_NEG;
  else if (is_punct(t, "(") && is_type_name(peek2(p)))
  {
    kind = EX_CAST;
    next(p);
    if (parse_type(p, &to) || expect(p, ")")) return NULL;
  }
  else
    return parse_primary(p);
  if (kind != EX_CAST) next(p);
  Expr* l = parse_unary(p);
  if (!l) return NULL;
  Expr* e = new_expr(p, kind, t->line);
  if (!e) return NULL;
  e->l = l;
  if (kind == EX_CAST) e->type = to;
  return e;
}

// Un livello di operatori binari, a sinistra: ops[i] diventa kinds[i].
static Expr* parse_level(Parser* p, Expr* (*sub)(Parser*),
                         const char** ops, const ExprKind* kinds)
{
  Expr* l = sub(p);
  if (!l) return NULL;
  for (;;)
  {
    const Tok* t = peek(p);
    int i = 0;
    while (ops[i] != NULL && !is_punct(t, ops[i])) ++i;
    if (ops[i] == NULL) return l;
    next(p);
    Expr* r = sub(p);
    if (!r) return NULL;
    Expr* e = new_expr(p, kinds[i], t->line);
    if (!e) return NULL;
    e->l = l;
    e->r = r;
    l = e;
  }
}

static Expr* parse_sum(Parser* p)
{
  static const char* ops[] = { "+", "-", NULL };
  static const ExprKind k[] = { EX_ADD, EX_SUB };
  return parse_level(p, parse_unary, ops, k);
}

static Expr* parse_rel(Parser* p)
{
  static const char* ops[] = { "<", "<=", ">", ">=", NULL };
  static const ExprKind k[] = { EX_LT, EX_LE, EX_GT, EX_GE };
  return parse_level(p, parse_sum, ops, k);
}

static Expr* parse_eq(Parser* p)
{
  static const char* ops[] = { "==", "!=", NULL };
  static const ExprKind k[] = { EX_EQ, EX_NE };
  return parse_level(p, parse_rel, ops, k);
}

static Expr* parse_and(Parser* p)
{
  static const char* ops[] = { "&&", NULL };
  static const ExprKind k[] = { EX_AND };
  return parse_level(p, parse_eq, ops, k);
}

static Expr* parse_expr(Parser* p)
{
  static const char* ops[] = { "||", NULL };
  static const ExprKind k[] = { EX_OR };
  return parse_level(p, parse_and, ops, k);
}

// --- le istruzioni ----------------------------------------------------------

static Stmt* parse_stmt(Parser* p);

// Un blocco dopo `what` (if (...), else, while (...)): la '{' e' obbligatoria.
// Le locali del blocco smettono di essere visibili alla sua '}'.
static int parse_block(Parser* p, const char* what, Stmt** out, int* end_line)
{
  const Tok* t = next(p);
  if (!is_punct(t, "{"))
    return vc_fail(t->line, "dopo '%s' ci vuole '{': le graffe sono obbligatorie", what);
  int mark = p->f->nvars;
  Stmt** tail = out;
  *out = NULL;
  for (;;)
  {
    t = peek(p);
    if (is_punct(t, "}")) break;
    if (t->kind == TK_EOF)
      return vc_fail(t->line, "blocco senza '}'");
    Stmt* s = parse_stmt(p);
    if (!s) return -1;
    *tail = s;
    tail = &s->next;
  }
  if (end_line) *end_line = t->line;
  next(p);
  for (int i = mark; i < p->f->nvars; ++i) p->active[i] = 0;
  return 0;
}

static Stmt* parse_cond_stmt(Parser* p, StmtKind kind, const char* what)
{
  const Tok* t = next(p);                 // if, while
  Stmt* s = new_stmt(p, kind, t->line);
  if (!s || expect(p, "(")) return NULL;
  s->e = parse_expr(p);
  if (!s->e || expr_end(p, ")")) return NULL;
  if (parse_block(p, what, &s->body, NULL)) return NULL;
  if (kind == ST_IF && is_ident(peek(p), "else"))
  {
    next(p);
    if (is_ident(peek(p), "if"))
      s->els = parse_cond_stmt(p, ST_IF, "if (...)");
    else if (parse_block(p, "else", &s->els, NULL))
      return NULL;
    if (!s->els) return NULL;
  }
  return s;
}

static Stmt* parse_stmt(Parser* p)
{
  const Tok* t = peek(p);

  if (is_type_name(t))
  {
    Type type;
    char name[VC_NAME];
    int line;
    if (parse_type(p, &type) || parse_name(p, "di una variabile", name, &line)) return NULL;
    if (is_punct(peek(p), ";"))
    {
      vc_fail(line, "'%s': una locale nasce con un valore", name);
      return NULL;
    }
    if (expect(p, "=")) return NULL;
    Stmt* s = new_stmt(p, ST_DECL, line);
    if (!s) return NULL;
    // Il nome e' visibile dopo il valore: in `uint32 x = x;` la x di destra
    // non e' dichiarata (in C sarebbe la nuova, ancora senza valore).
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, ";")) return NULL;
    s->var = add_var(p, name, type, line, 0);
    return s->var < 0 ? NULL : s;
  }
  if (is_ident(t, "if"))    return parse_cond_stmt(p, ST_IF, "if (...)");
  if (is_ident(t, "while")) return parse_cond_stmt(p, ST_WHILE, "while (...)");
  if (is_ident(t, "return"))
  {
    next(p);
    Stmt* s = new_stmt(p, ST_RETURN, t->line);
    if (!s) return NULL;
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, ";")) return NULL;
    return s;
  }
  if (t->kind == TK_IDENT && in_list(t->text, g_not_vc))
  {
    vc_fail(t->line, "'%s' non e' VC (docs/proposta-vc.md, 4.2)", t->text);
    return NULL;
  }
  if (t->kind == TK_IDENT && !in_list(t->text, g_keywords) && is_punct(peek2(p), "="))
  {
    next(p);
    next(p);
    int v = find_var(p, t->text);
    if (v < 0)
    {
      vc_fail(t->line, "'%s' non e' dichiarato", t->text);
      return NULL;
    }
    Stmt* s = new_stmt(p, ST_ASSIGN, t->line);
    if (!s) return NULL;
    s->var = v;
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, ";")) return NULL;
    return s;
  }
  vc_fail(t->line, "'%s': non ancora in vc", shown(t));
  return NULL;
}

// --- le funzioni ------------------------------------------------------------

static int parse_params(Parser* p)
{
  Func* f = p->f;
  const Tok* t = peek(p);
  if (is_ident(t, "void") && is_punct(peek2(p), ")"))
  {
    next(p);
    return 0;
  }
  if (is_punct(t, ")"))
    return vc_fail(t->line, "'%s()': in VC si scrive '%s(void)'", f->name, f->name);
  for (;;)
  {
    t = peek(p);
    if (f->nparams == VC_MAX_PARAM)
      return vc_fail(t->line, "'%s': piu' di %d argomenti, non e' VC", f->name, VC_MAX_PARAM);
    Type type;
    char name[VC_NAME];
    int line;
    if (parse_type(p, &type) || parse_name(p, "di un parametro", name, &line)) return -1;
    if (add_var(p, name, type, line, 1) < 0) return -1;
    ++f->nparams;
    if (!is_punct(peek(p), ",")) return 0;
    next(p);
  }
}

static int parse_func(Parser* p)
{
  const Tok* t = peek(p);
  if (p->u->nfunc >= VC_MAX_FUNC)
    return vc_fail(t->line, "troppe funzioni (il tetto e' %d)", VC_MAX_FUNC);
  Func* f = &p->u->func[p->u->nfunc];
  memset(f, 0, sizeof *f);
  memset(p->active, 0, sizeof p->active);
  p->f = f;
  f->line = t->line;
  if (parse_type(p, &f->ret)) return -1;
  if (parse_name(p, "di una funzione", f->name, NULL)) return -1;
  for (int i = 0; i < p->u->nfunc; ++i)
    if (strcmp(f->name, p->u->func[i].name) == 0)
      return vc_fail(f->line, "'%s': gia' definita alla riga %d", f->name, p->u->func[i].line);
  if (expect(p, "(")) return -1;
  if (parse_params(p)) return -1;
  if (expect(p, ")")) return -1;
  if (is_punct(peek(p), ";"))
    return vc_fail(peek(p)->line, "'%s': una dichiarazione senza corpo, non ancora in vc",
                   f->name);
  char what[VC_NAME + 8];
  snprintf(what, sizeof what, "%s(...)", f->name);
  if (parse_block(p, what, &f->body, &f->end_line)) return -1;
  ++p->u->nfunc;
  return 0;
}

int vc_parse(const TokList* toks, Unit* u)
{
  Parser p;
  memset(&p, 0, sizeof p);
  p.t = toks;
  p.u = u;
  u->nfunc = 0;
  u->nexpr = 0;
  u->nstmt = 0;
  while (peek(&p)->kind != TK_EOF)
    if (parse_func(&p)) return -1;
  return 0;
}
