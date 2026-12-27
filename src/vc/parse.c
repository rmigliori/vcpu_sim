// ---------------------------------------------------------------------------
//  parse.c — la fase 1 di vc, la sintassi: dai token all'albero
//  (27/12/2026, §3.126).
//
//  Discesa ricorsiva. La grammatica del primo passo:
//
//      unita'     := funzione* EOF
//      funzione   := 'uint32' NOME '(' parametri ')' '{' 'return' espr ';' '}'
//      parametri  := 'void' | 'uint32' NOME (',' 'uint32' NOME)*   al massimo 4
//      espr       := primario (('+' | '-') primario)*              a sinistra
//      primario   := NOME | COSTANTE | '(' espr ')'
//
//  Un costrutto C che VC rifiuta per regola (int, f() senza void) ha il suo
//  messaggio; uno che VC accettera' piu' avanti dice "non ancora in vc".
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

typedef struct
{
  const TokList* t;
  int            at;
  Unit*          u;
} Parser;

// I tipi del C che VC rifiuta per nome (docs/proposta-vc.md, sezione 3).
static const char* g_c_types[] = {
  "int", "long", "short", "unsigned", "signed", "double", NULL
};

// I tipi di VC che il primo passo non ha ancora.
static const char* g_vc_types_later[] = {
  "uint8", "uint16", "uint64", "sint8", "sint16", "sint32", "sint64",
  "float32", "boolean", "char", "void", "float", NULL
};

// Le parole chiave del C: non sono nomi.
static const char* g_keywords[] = {
  "auto", "break", "case", "char", "const", "continue", "default", "do",
  "double", "else", "enum", "extern", "float", "for", "goto", "if", "inline",
  "int", "long", "register", "restrict", "return", "short", "signed",
  "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned",
  "void", "volatile", "while", "_Bool", "_Noreturn", "_Static_assert", NULL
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

// Un tipo: nel primo passo solo uint32.
static int parse_type(Parser* p)
{
  const Tok* t = next(p);
  if (is_ident(t, "uint32")) return 0;
  if (t->kind == TK_IDENT && in_list(t->text, g_c_types))
    return vc_fail(t->line, "'%s' non e' un tipo di VC: si scrive uint32 o sint32", t->text);
  if (t->kind == TK_IDENT && in_list(t->text, g_vc_types_later))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return vc_fail(t->line, "atteso un tipo, trovato '%s'", shown(t));
}

static int parse_name(Parser* p, const char* what, char out[VC_NAME])
{
  const Tok* t = next(p);
  if (t->kind != TK_IDENT || in_list(t->text, g_keywords) ||
      strcmp(t->text, "uint32") == 0 || in_list(t->text, g_vc_types_later))
    return vc_fail(t->line, "atteso il nome %s, trovato '%s'", what, shown(t));
  memcpy(out, t->text, VC_NAME);
  return 0;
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

static Expr* parse_expr(Parser* p, const Func* f);

static Expr* parse_primary(Parser* p, const Func* f)
{
  const Tok* t = next(p);
  if (t->kind == TK_IDENT)
  {
    for (int i = 0; i < f->nparams; ++i)
      if (strcmp(t->text, f->params[i]) == 0)
      {
        Expr* e = new_expr(p, EX_PARAM, t->line);
        if (e) e->param = i;
        return e;
      }
    vc_fail(t->line, "'%s' non e' dichiarato", t->text);
    return NULL;
  }
  if (t->kind == TK_NUM)
  {
    // Senza u la costante e' un int del C (docs/proposta-vc.md, 4.3 b).
    if (!t->has_u)
    {
      vc_fail(t->line, "'%s': in VC una costante intera ha il suffisso u (%su)",
              t->text, t->text);
      return NULL;
    }
    if (t->value > 0xFFFFFFFFu)
    {
      vc_fail(t->line, "'%s' non sta in 32 bit", t->text);
      return NULL;
    }
    Expr* e = new_expr(p, EX_CONST, t->line);
    if (e) e->value = t->value;
    return e;
  }
  if (is_punct(t, "("))
  {
    Expr* e = parse_expr(p, f);
    if (!e || expect(p, ")")) return NULL;
    return e;
  }
  if (t->kind == TK_EOF)
    vc_fail(t->line, "attesa un'espressione, trovata la fine del file");
  else
    vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return NULL;
}

static Expr* parse_expr(Parser* p, const Func* f)
{
  Expr* l = parse_primary(p, f);
  if (!l) return NULL;
  for (;;)
  {
    const Tok* t = peek(p);
    ExprKind k;
    if (is_punct(t, "+"))      k = EX_ADD;
    else if (is_punct(t, "-")) k = EX_SUB;
    else return l;
    next(p);
    Expr* r = parse_primary(p, f);
    if (!r) return NULL;
    Expr* e = new_expr(p, k, t->line);
    if (!e) return NULL;
    e->l = l;
    e->r = r;
    l = e;
  }
}

static int parse_params(Parser* p, Func* f)
{
  const Tok* t = peek(p);
  if (is_ident(t, "void") && is_punct(&p->t->tok[p->at + 1], ")"))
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
    if (parse_type(p)) return -1;
    char* name = f->params[f->nparams];
    if (parse_name(p, "di un parametro", name)) return -1;
    for (int i = 0; i < f->nparams; ++i)
      if (strcmp(name, f->params[i]) == 0)
        return vc_fail(t->line, "'%s': due parametri con lo stesso nome", name);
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
  f->line = t->line;
  if (parse_type(p)) return -1;
  if (parse_name(p, "di una funzione", f->name)) return -1;
  for (int i = 0; i < p->u->nfunc; ++i)
    if (strcmp(f->name, p->u->func[i].name) == 0)
      return vc_fail(f->line, "'%s': gia' definita alla riga %d", f->name, p->u->func[i].line);
  if (expect(p, "(")) return -1;
  if (parse_params(p, f)) return -1;
  if (expect(p, ")")) return -1;
  if (expect(p, "{")) return -1;

  t = next(p);
  if (!is_ident(t, "return"))
    return vc_fail(t->line, "'%s': non ancora in vc (il corpo e' un solo return)", shown(t));
  f->ret = parse_expr(p, f);
  if (!f->ret) return -1;
  // Un operatore dopo l'espressione e' uno che il primo passo non ha (a * 2u)
  t = peek(p);
  if (t->kind == TK_PUNCT && !is_punct(t, ";") && !is_punct(t, ")") && !is_punct(t, "}"))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  if (expect(p, ";")) return -1;
  t = next(p);
  if (!is_punct(t, "}"))
    return vc_fail(t->line, "'%s': non ancora in vc (il corpo e' un solo return)", shown(t));
  ++p->u->nfunc;
  return 0;
}

int vc_parse(const TokList* toks, Unit* u)
{
  Parser p = { toks, 0, u };
  u->nfunc = 0;
  u->nexpr = 0;
  while (peek(&p)->kind != TK_EOF)
    if (parse_func(&p)) return -1;
  return 0;
}
