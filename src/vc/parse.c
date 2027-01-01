// ---------------------------------------------------------------------------
//  parse.c — la fase 1 di vc, la sintassi: dai token all'albero
//  (27/12/2026, §3.126; il corpo delle funzioni §3.127; le chiamate §3.130;
//  le strutture, i puntatori e le globali §3.131).
//
//  Discesa ricorsiva. La grammatica:
//
//      unita'     := (struttura | globale | funzione)* EOF
//      struttura  := 'typedef' 'struct' T '{' (tipo NOME ';')+ '}' T ';'
//      globale    := ('extern' | 'static')? tipo NOME ('[' COSTANTE ']')? ';'
//      funzione   := tiporit NOME '(' parametri ')' (blocco | ';')
//      parametri  := 'void' | tipo NOME (',' tipo NOME)*          al massimo 4
//      tiporit    := tipo | 'void'
//      tipo       := base '*'*
//      base       := 'uint32' | 'sint32' | 'boolean' | 'void' | T | 'struct' T
//      blocco     := '{' istruzione* '}'
//      istruzione := semplice ';'
//                  | 'if' '(' espr ')' blocco ('else' (blocco | if))?
//                  | 'while' '(' espr ')' blocco
//                  | 'for' '(' semplice ';' espr ';' semplice ')' blocco
//                  | 'return' espr? ';'
//                  | ('(' 'void' ')')? chiamata ';'
//      semplice   := tipo NOME '=' espr                            la locale
//                  | unario '=' espr               x, g, p->f, g.f, *p, a[i]
//                  | unario ('++' | '--')
//      espr       := o
//      o          := e ('||' e)*
//      e          := uguale ('&&' uguale)*
//      uguale     := relaz (('==' | '!=') relaz)*
//      relaz      := somma (('<' | '<=' | '>' | '>=') somma)*
//      somma      := unario (('+' | '-') unario)*
//      unario     := ('!' | '-' | '*' | '&') unario | '(' tipo ')' unario
//                  | postfisso
//      postfisso  := primario (('->' | '.') NOME | '[' espr ']')*
//      primario   := NOME | chiamata | COSTANTE | 'TRUE' | 'FALSE' | 'NULL'
//                  | '(' espr ')'
//      chiamata   := NOME '(' (espr (',' espr)*)? ')'
//
//  Una COSTANTE senza suffisso e' sint32 e deve starci; con u e' uint32
//  (deciso il 27/12, §3.128: e' il C con int a 32 bit, e MISRA 7.2).
//
//  La precedenza e' quella del C. I tipi li controlla types.c: qui a < b < c
//  si legge, e la' si rifiuta. Anche f(g(x)) si legge, e types.c lo rifiuta:
//  una chiamata per istruzione (§3.130).
//
//  LE REGOLE DECISE IL 27/12 che stanno nella sintassi:
//    le graffe obbligatorie dopo if, else e while          MISRA 15.6  §3.127
//    una locale nasce con un valore                         MISRA 9.1   §3.127
//    una locale non nasconde un nome visibile               MISRA 5.3   §3.127
//    l'assegnamento e' un'istruzione, non un'espressione    MISRA 13.4  §3.127
//    una dichiarazione da' un nome ai parametri             MISRA 8.2   §3.130
//    la definizione combacia con la dichiarazione           MISRA 8.3   §3.130
//
//  E QUELLE DEL 28/12 (§3.131):
//    typedef struct T { ... } T; il tag e' il nome. Dentro la struttura, e
//    per un tipo definito dopo, si scrive struct T*
//    i campi: uint32, sint32, puntatori, strutture gia' definite (annidate
//    per valore). Un boolean in memoria e' un byte: non ancora in vc
//    una struttura non si passa e non si restituisce per valore: MAI. Si
//    passa un puntatore
//    una locale struttura nasce con la copia di una dello stesso tipo
//    (le locali in memoria, §3.146; il tipo lo controlla types.c)
//    void* non e' VC: un puntatore ha il tipo di cio' a cui punta
//    una globale parte a zero: l'inizializzatore non ancora in vc
//
//  E QUELLE DEGLI ARRAY E DEL FOR (28/12, §3.132 e §3.133):
//    un array e' globale: T a[N]; con N costante > 0, anche extern. Gli
//    elementi: uint32, sint32, puntatori, strutture. Non ancora: un array
//    in una struttura, locale, di array, di boolean
//    un parametro si scrive T* a, non T a[]
//    x++ e x-- stanno da soli, o nel passo del for: mai in un'espressione
//    (MISRA 13.3)
//    il for ha tre campi; il ciclo infinito si scrive while (TRUE)
//
//  LA DISPOSIZIONE IN MEMORIA e' quella del C coi puntatori a 4 byte
//  (docs/proposta-vc.md, sezione 6): i campi nell'ordine, ognuno al suo
//  allineamento. Oggi ogni campo e' una parola (uint32, sint32, puntatori, e
//  strutture fatte di parole), quindi gli offset sono 0, 4, 8...
//
//  UNA FUNZIONE SI DICHIARA PRIMA DI CHIAMARLA: il C99 non ha dichiarazioni
//  implicite. Il suo nome e' visibile dalla sua firma in poi, quindi anche nel
//  suo corpo: f che chiama f si legge, e types.c la rifiuta come ricorsione.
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
  Func*          f;                     // la funzione di cui si legge il corpo
  int            active[VC_MAX_VARS];   // la variabile e' visibile qui
  Func           firma;                 // la firma appena letta
  // le static del corpo (§3.147): il nome del C, la globale che e', la riga
  char           sname[VC_MAX_STATIC][VC_NAME];
  int            sglob[VC_MAX_STATIC];
  int            sline[VC_MAX_STATIC];
  int            sactive[VC_MAX_STATIC];
  int            nstatic;
} Parser;

// I tipi del C che VC rifiuta per nome (docs/proposta-vc.md, sezione 3).
static const char* g_c_types[] = {
  "int", "long", "short", "unsigned", "signed", "double", NULL
};

// I tipi di VC che vc non ha ancora.
static const char* g_vc_types_later[] = {
  "uint8", "uint16", "uint64", "sint8", "sint16", "sint64",
  "float32", "char", "float", NULL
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
  "uint32", "sint32", "boolean", "TRUE", "FALSE", "NULL", NULL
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

static const Tok* peek_at(Parser* p, int k)
{
  int i = p->at;
  while (k-- > 0 && p->t->tok[i].kind != TK_EOF) ++i;
  return &p->t->tok[i];
}

static const Tok* peek2(Parser* p)
{
  return peek_at(p, 1);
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
  if (is_punct(t, "++") || is_punct(t, "--"))
    return vc_fail(t->line, "'%s' dentro un'espressione: x%s sta da solo, come istruzione "
                   "(MISRA 13.3)", t->text, t->text);
  if (is_punct(t, term))
  {
    next(p);
    return 0;
  }
  if (t->kind == TK_PUNCT && !is_punct(t, ";") && !is_punct(t, ")") &&
      !is_punct(t, "{") && !is_punct(t, "}") && !is_punct(t, ","))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  return vc_fail(t->line, "atteso '%s', trovato '%s'", term, shown(t));
}

// Una struttura col nome dato che si vede qui: del file, o di un blocco
// aperto (§3.148).
static int find_struct(Parser* p, const char* name)
{
  for (int i = 0; i < p->u->nst; ++i)
    if (!p->u->st[i].hidden && strcmp(p->u->st[i].name, name) == 0) return i;
  return -1;
}

// Anche quelle dei blocchi chiusi: un nome di tipo e' unico nel file.
static int find_struct_any(Parser* p, const char* name)
{
  for (int i = 0; i < p->u->nst; ++i)
    if (strcmp(p->u->st[i].name, name) == 0) return i;
  return -1;
}

// Il nome T di una struttura gia' definita: da solo e' un tipo.
static int is_struct_name(Parser* p, const char* name)
{
  int i = find_struct(p, name);
  return i >= 0 && p->u->st[i].typedefd;
}

// struct T: la struttura T, creata incompleta se non c'e' ancora.
static int struct_ref(Parser* p, const char* name, int line)
{
  int i = find_struct(p, name);
  if (i >= 0) return i;
  if (p->u->nst >= VC_MAX_STRUCT)
    return vc_fail(line, "troppe strutture (il tetto e' %d)", VC_MAX_STRUCT);
  Struct* s = &p->u->st[p->u->nst];
  memset(s, 0, sizeof *s);
  memcpy(s->name, name, VC_NAME);
  s->line = line;
  s->type = vc_struct_type(p->u->nst, line);
  if (s->type < 0) return -1;
  return p->u->nst++;
}

static int is_type_name(Parser* p, const Tok* t)
{
  return t->kind == TK_IDENT &&
         (is_ident(t, "uint32") || is_ident(t, "sint32") || is_ident(t, "boolean") ||
          is_ident(t, "void") || is_ident(t, "struct") || is_struct_name(p, t->text) ||
          in_list(t->text, g_c_types) || in_list(t->text, g_vc_types_later));
}

// Un tipo: la base, poi gli asterischi. void solo dove allow_void: il tipo
// restituito da una funzione.
static int parse_type(Parser* p, Type* out, int allow_void)
{
  const Tok* t = next(p);
  Type base;
  if (is_ident(t, "uint32"))       base = TY_UINT32;
  else if (is_ident(t, "sint32"))  base = TY_SINT32;
  else if (is_ident(t, "boolean")) base = TY_BOOL;
  else if (is_ident(t, "void"))    base = TY_VOID;
  else if (is_ident(t, "struct"))
  {
    const Tok* n = next(p);
    if (n->kind != TK_IDENT || in_list(n->text, g_keywords))
      return vc_fail(n->line, "dopo 'struct' ci vuole il nome di una struttura, trovato '%s'",
                     shown(n));
    int st = struct_ref(p, n->text, n->line);
    if (st < 0) return -1;
    base = p->u->st[st].type;
  }
  else if (t->kind == TK_IDENT && is_struct_name(p, t->text))
    base = p->u->st[find_struct(p, t->text)].type;
  else if (t->kind == TK_IDENT && in_list(t->text, g_c_types))
    return vc_fail(t->line, "'%s' non e' un tipo di VC: si scrive uint32 o sint32", t->text);
  else if (t->kind == TK_IDENT && in_list(t->text, g_vc_types_later))
    return vc_fail(t->line, "'%s': non ancora in vc", t->text);
  else
    return vc_fail(t->line, "atteso un tipo, trovato '%s'", shown(t));

  if (base == TY_VOID && is_punct(peek(p), "*"))
    return vc_fail(t->line, "'void*' non e' VC: un puntatore ha il tipo di cio' a cui punta");
  if (base == TY_BOOL && is_punct(peek(p), "*"))
    return vc_fail(t->line, "'boolean*': un boolean in memoria non ancora in vc");
  while (is_punct(peek(p), "*"))
  {
    next(p);
    base = vc_ptr_to(base, t->line);
    if (base < 0) return -1;
  }
  if (base == TY_VOID && !allow_void)
    return vc_fail(t->line, "'void' qui non e' un tipo: void e' solo cio' che una "
                   "funzione restituisce");
  *out = base;
  return 0;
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

// Una static del corpo col nome del C, visibile qui: il suo indice, o -1.
static int find_static(Parser* p, const char* name)
{
  for (int i = p->nstatic - 1; i >= 0; --i)
    if (p->sactive[i] && strcmp(p->sname[i], name) == 0) return i;
  return -1;
}

static int find_func(Parser* p, const char* name)
{
  for (int i = 0; i < p->u->nfunc; ++i)
    if (strcmp(p->u->func[i].name, name) == 0) return i;
  return -1;
}

static int find_global(Parser* p, const char* name)
{
  for (int i = 0; i < p->u->nglob; ++i)
    if (strcmp(p->u->glob[i].name, name) == 0) return i;
  return -1;
}

// Un nome nuovo del corpo non nasconde un nome che si vede (MISRA 5.3): un
// parametro, una locale, una static, una globale, un tipo.
static int check_new_name(Parser* p, const char* name, int line, int is_param)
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
  int s = find_static(p, name);
  if (s >= 0)
    return vc_fail(line, "'%s' nasconde la static della riga %d", name, p->sline[s]);
  int g = find_global(p, name);
  if (g >= 0)
    return vc_fail(line, "'%s' nasconde la globale della riga %d", name, p->u->glob[g].line);
  if (is_struct_name(p, name))
    return vc_fail(line, "'%s' e' il nome di un tipo", name);
  return 0;
}

// Una variabile nuova, visibile da qui alla fine del suo blocco.
static int add_var(Parser* p, const char* name, Type type, int line, int is_param)
{
  Func* f = p->f;
  if (check_new_name(p, name, line, is_param)) return -1;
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

// Una chiamata: il nome e' gia' letto (t), il prossimo token e' '('. Il
// numero e i tipi degli argomenti li controlla types.c.
static Expr* parse_call(Parser* p, const Tok* t)
{
  int callee = find_func(p, t->text);
  if (callee < 0)
  {
    vc_fail(t->line, "'%s' non e' dichiarata: in C99 una funzione si dichiara prima "
            "di chiamarla", t->text);
    return NULL;
  }
  Expr* e = new_expr(p, EX_CALL, t->line);
  if (!e || expect(p, "(")) return NULL;
  e->callee = callee;
  if (is_punct(peek(p), ")"))
  {
    next(p);
    return e;
  }
  for (;;)
  {
    Expr* a = parse_expr(p);
    if (!a) return NULL;
    if (e->nargs == VC_MAX_PARAM)
    {
      vc_fail(t->line, "'%s': piu' di %d argomenti, non e' VC", t->text, VC_MAX_PARAM);
      return NULL;
    }
    e->args[e->nargs++] = a;
    if (is_punct(peek(p), ","))
    {
      next(p);
      continue;
    }
    if (expr_end(p, ")")) return NULL;
    return e;
  }
}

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
  if (is_ident(t, "NULL"))
    return new_expr(p, EX_NULL, t->line);
  if (t->kind == TK_IDENT)
  {
    if (is_punct(peek(p), "(")) return parse_call(p, t);
    int v = find_var(p, t->text);
    if (v >= 0)
    {
      Expr* e = new_expr(p, EX_VAR, t->line);
      if (e) e->var = v;
      return e;
    }
    int st = find_static(p, t->text);       // una static: la sua globale
    int g = st >= 0 ? p->sglob[st] : find_global(p, t->text);
    if (g < 0)
    {
      int st = find_struct_any(p, t->text);  // un tipo di un blocco chiuso
      if (st >= 0 && p->u->st[st].hidden)
        vc_fail(t->line, "'%s' e' un tipo del blocco della riga %d: qui non si vede", t->text,
                p->u->st[st].line);
      else
        vc_fail(t->line, "'%s' non e' dichiarato", t->text);
      return NULL;
    }
    Expr* e = new_expr(p, EX_GLOBAL, t->line);
    if (e) e->var = g;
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

// -> e . legano piu' di ogni unario (C11 6.5.2): &p->f e' &(p->f).
static Expr* parse_postfix(Parser* p)
{
  Expr* e = parse_primary(p);
  while (e)
  {
    const Tok* t = peek(p);
    if (is_punct(t, "["))
    {
      next(p);
      Expr* x = new_expr(p, EX_INDEX, t->line);
      if (!x) return NULL;
      x->l = e;
      x->r = parse_expr(p);
      if (!x->r || expr_end(p, "]")) return NULL;
      e = x;
      continue;
    }
    int arrow = is_punct(t, "->");
    if (!arrow && !is_punct(t, ".")) return e;
    next(p);
    const Tok* n = next(p);
    if (n->kind != TK_IDENT)
    {
      vc_fail(n->line, "dopo '%s' ci vuole il nome di un campo, trovato '%s'", t->text, shown(n));
      return NULL;
    }
    Expr* m = new_expr(p, EX_MEMBER, t->line);
    if (!m) return NULL;
    m->l     = e;
    m->arrow = arrow;
    memcpy(m->name, n->text, VC_NAME);
    e = m;
  }
  return NULL;
}

// ! - * & si applicano a un unario, come la conversione (C11 6.5.3, 6.5.4).
static Expr* parse_unary(Parser* p)
{
  const Tok* t = peek(p);
  Type to = TY_UINT32;
  ExprKind kind;
  if (is_punct(t, "!"))      kind = EX_NOT;
  else if (is_punct(t, "-")) kind = EX_NEG;
  else if (is_punct(t, "*")) kind = EX_DEREF;
  else if (is_punct(t, "&")) kind = EX_ADDR;
  else if (is_punct(t, "(") && is_type_name(p, peek2(p)))
  {
    kind = EX_CAST;
    next(p);
    if (parse_type(p, &to, 0) || expect(p, ")")) return NULL;
  }
  else
    return parse_postfix(p);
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
static int parse_dim(Parser* p, Type* type, const char* name, int line);
static int parse_typedef(Parser* p, int in_block);

// static T x; in un corpo (§3.147; docs/proposta-vc.md, 4.9): una globale
// col nome della funzione, f.x (f.x.2 in un blocco fratello), che il corpo
// chiama x fino alla fine del blocco. Parte a zero una volta, come le
// globali: niente inizializzatore. Un array si', un boolean no (e' un byte in
// memoria). Nell'IR e' "global f.x: 4 byte, static", nel .vasm _S1.
static int parse_static_local(Parser* p)
{
  next(p);                                  // static
  Type type;
  char name[VC_NAME];
  int line;
  if (parse_type(p, &type, 0) || parse_name(p, "di una variabile", name, &line)) return -1;
  if (is_punct(peek(p), "[") && parse_dim(p, &type, name, line)) return -1;
  if (type == TY_BOOL)
    return vc_fail(line, "'%s': un boolean in memoria non ancora in vc", name);
  if (vc_is_struct(type) && !vc_struct_of(type)->complete)
    return vc_fail(line, "'%s': la struttura '%s' non e' definita", name, vc_type_name(type));
  if (is_punct(peek(p), "="))
    return vc_fail(line, "'%s': l'inizializzatore di una static non ancora in vc (parte a "
                   "zero)", name);
  if (expect(p, ";") || check_new_name(p, name, line, 0)) return -1;
  if (p->nstatic >= VC_MAX_STATIC)
    return vc_fail(line, "'%s': troppe static (il tetto e' %d)", p->f->name, VC_MAX_STATIC);
  if (p->u->nglob >= VC_MAX_GLOBAL)
    return vc_fail(line, "troppe globali (il tetto e' %d)", VC_MAX_GLOBAL);
  char full[2 * VC_NAME + 16];
  snprintf(full, sizeof full, "%s.%s", p->f->name, name);
  for (int k = 2; find_global(p, full) >= 0; ++k)
    snprintf(full, sizeof full, "%s.%s.%d", p->f->name, name, k);
  if (strlen(full) >= VC_NAME)
    return vc_fail(line, "'%s': un nome troppo lungo per l'IR", full);
  Global* g = &p->u->glob[p->u->nglob];
  memset(g, 0, sizeof *g);
  memcpy(g->name, full, VC_NAME);
  g->type      = type;
  g->line      = line;
  g->is_static = 1;
  g->defined   = 1;
  int s = p->nstatic++;
  memcpy(p->sname[s], name, VC_NAME);
  p->sglob[s]   = p->u->nglob++;
  p->sline[s]   = line;
  p->sactive[s] = 1;
  return 0;
}

// Un blocco dopo `what` (if (...), else, while (...)): la '{' e' obbligatoria.
// Le locali del blocco smettono di essere visibili alla sua '}'.
static int parse_block(Parser* p, const char* what, Stmt** out, int* end_line)
{
  const Tok* t = next(p);
  if (!is_punct(t, "{"))
    return vc_fail(t->line, "dopo '%s' ci vuole '{': le graffe sono obbligatorie", what);
  int mark = p->f->nvars, smark = p->nstatic, tmark = p->u->nst;
  Stmt** tail = out;
  *out = NULL;
  for (;;)
  {
    t = peek(p);
    if (is_punct(t, "}")) break;
    if (t->kind == TK_EOF)
      return vc_fail(t->line, "blocco senza '}'");
    if (is_ident(t, "static"))              // non e' un'istruzione: una globale
    {
      if (parse_static_local(p)) return -1;
      continue;
    }
    if (is_ident(t, "typedef"))             // un tipo del blocco (§3.148)
    {
      if (parse_typedef(p, 1)) return -1;
      continue;
    }
    Stmt* s = parse_stmt(p);
    if (!s) return -1;
    *tail = s;
    tail = &s->next;
  }
  if (end_line) *end_line = t->line;
  next(p);
  for (int i = mark; i < p->f->nvars; ++i) p->active[i] = 0;
  for (int i = smark; i < p->nstatic; ++i) p->sactive[i] = 0;
  for (int i = tmark; i < p->u->nst; ++i)
    if (p->u->st[i].block) p->u->st[i].hidden = 1;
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

// Una chiamata da sola: f(x); o (void)f(x);
static Stmt* parse_call_stmt(Parser* p, int discard)
{
  const Tok* t = next(p);
  if (t->kind != TK_IDENT || !is_punct(peek(p), "("))
  {
    vc_fail(t->line, "dopo '(void)' ci vuole una chiamata, trovato '%s'", shown(t));
    return NULL;
  }
  Stmt* s = new_stmt(p, ST_CALL, t->line);
  if (!s) return NULL;
  s->discard = discard;
  s->e = parse_call(p, t);
  if (!s->e || expr_end(p, ";")) return NULL;
  return s;
}

// Un'istruzione semplice, che finisce con `term`: la nascita di una locale
// (se allow_decl), un assegnamento, x++ o x--. La usano parse_stmt e i campi
// del for (§3.133).
static Stmt* parse_simple(Parser* p, const char* term, int allow_decl)
{
  const Tok* t = peek(p);

  if (allow_decl && is_ident(t, "static"))  // dal blocco la prende parse_block
  {
    vc_fail(t->line, "una static si dichiara da sola in un blocco, non nel for");
    return NULL;
  }
  if (allow_decl && is_type_name(p, t))
  {
    Type type;
    char name[VC_NAME];
    int line;
    if (parse_type(p, &type, 0) || parse_name(p, "di una variabile", name, &line)) return NULL;
    if (is_punct(peek(p), "["))
    {
      vc_fail(line, "'%s': un array locale non ancora in vc", name);
      return NULL;
    }
    if (is_punct(peek(p), term))
    {
      vc_fail(line, "'%s': una locale nasce con un valore", name);
      return NULL;
    }
    if (expect(p, "=")) return NULL;
    Stmt* s = new_stmt(p, ST_DECL, line);
    if (!s) return NULL;
    if (is_punct(peek(p), "{"))             // = { 0 } (§3.148): il tipo lo guarda types.c
    {
      next(p);
      const Tok* z = next(p);
      if (z->kind == TK_NUM && z->value == 0 && strcmp(z->text, "0") != 0 &&
          is_punct(peek(p), "}"))
      {
        vc_fail(line, "'%s': si scrive { 0 }", name);
        return NULL;
      }
      if (z->kind != TK_NUM || strcmp(z->text, "0") != 0 || !is_punct(next(p), "}"))
      {
        vc_fail(line, "'%s': un inizializzatore fra graffe diverso da { 0 } non ancora in vc",
                name);
        return NULL;
      }
      if (expr_end(p, term)) return NULL;
      s->zero = 1;
      s->var = add_var(p, name, type, line, 0);
      if (s->var < 0) return NULL;
      return s;
    }
    // Il nome e' visibile dopo il valore: in `uint32 x = x;` la x di destra
    // non e' dichiarata (in C sarebbe la nuova, ancora senza valore).
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, term)) return NULL;
    s->var = add_var(p, name, type, line, 0);
    return s->var < 0 ? NULL : s;
  }
  // un assegnamento, x++ o x--: a sinistra x, g, p->f, g.f, *p, a[i]. Che
  // sia uno di questi lo controlla types.c.
  if ((t->kind == TK_IDENT && !in_list(t->text, g_keywords)) || is_punct(t, "*") ||
      is_punct(t, "("))
  {
    Expr* lhs = parse_unary(p);
    if (!lhs) return NULL;
    const Tok* op = next(p);
    // *p++ in C e' *(p++): il ++ postfisso lega piu' del *, e cresce p, non
    // *p. Qui *p e' gia' letto: si rifiuta, invece di dargli l'altro senso
    if ((is_punct(op, "++") || is_punct(op, "--")) && is_punct(t, "*"))
    {
      vc_fail(op->line, "'*p%s' in C e' *(p%s), e cambia p: per cambiare *p si scrive "
              "(*p)%s", op->text, op->text, op->text);
      return NULL;
    }
    if (is_punct(op, "++") || is_punct(op, "--"))
    {
      Stmt* s = new_stmt(p, ST_INCR, t->line);
      if (!s) return NULL;
      s->lhs   = lhs;
      s->delta = is_punct(op, "++") ? 1 : -1;
      return expect(p, term) ? NULL : s;
    }
    if (!is_punct(op, "="))
    {
      vc_fail(op->line, "'%s': non ancora in vc", shown(op));
      return NULL;
    }
    Stmt* s = new_stmt(p, ST_ASSIGN, t->line);
    if (!s) return NULL;
    s->lhs = lhs;
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, term)) return NULL;
    return s;
  }
  if (is_punct(t, "++") || is_punct(t, "--"))
    vc_fail(t->line, "'%sx': in VC si scrive x%s", t->text, t->text);
  else
    vc_fail(t->line, "'%s': non ancora in vc", shown(t));
  return NULL;
}

// for (init; cond; passo) { ... }: i tre campi ci sono tutti (§3.133). La
// variabile nata in init vive fino alla fine del for.
static Stmt* parse_for(Parser* p)
{
  const Tok* t = next(p);                 // for
  Stmt* s = new_stmt(p, ST_FOR, t->line);
  if (!s || expect(p, "(")) return NULL;
  int mark = p->f->nvars;
  if (is_punct(peek(p), ";"))
  {
    vc_fail(t->line, "il for ha tre campi: il ciclo infinito si scrive while (TRUE)");
    return NULL;
  }
  s->init = parse_simple(p, ";", 1);
  if (!s->init) return NULL;
  if (is_punct(peek(p), ";"))
  {
    vc_fail(t->line, "il for ha tre campi: il ciclo infinito si scrive while (TRUE)");
    return NULL;
  }
  s->e = parse_expr(p);
  if (!s->e || expr_end(p, ";")) return NULL;
  if (is_punct(peek(p), ")"))
  {
    vc_fail(t->line, "il for ha tre campi: il ciclo infinito si scrive while (TRUE)");
    return NULL;
  }
  const Tok* ps = peek(p);
  if (ps->kind == TK_IDENT && is_punct(peek2(p), "("))
  {
    vc_fail(ps->line, "il passo del for e' x++, x-- o un assegnamento, non una chiamata");
    return NULL;
  }
  s->step = parse_simple(p, ")", 0);
  if (!s->step) return NULL;
  if (parse_block(p, "for (...)", &s->body, NULL)) return NULL;
  for (int i = mark; i < p->f->nvars; ++i) p->active[i] = 0;
  return s;
}

static Stmt* parse_stmt(Parser* p)
{
  const Tok* t = peek(p);

  if (is_ident(t, "if"))    return parse_cond_stmt(p, ST_IF, "if (...)");
  if (is_ident(t, "while")) return parse_cond_stmt(p, ST_WHILE, "while (...)");
  if (is_ident(t, "for"))   return parse_for(p);
  if (is_ident(t, "return"))
  {
    next(p);
    Stmt* s = new_stmt(p, ST_RETURN, t->line);
    if (!s) return NULL;
    if (is_punct(peek(p), ";"))
    {
      next(p);
      return s;                           // return; -- e resta NULL
    }
    s->e = parse_expr(p);
    if (!s->e || expr_end(p, ";")) return NULL;
    return s;
  }
  if (is_punct(t, "(") && is_ident(peek2(p), "void") && is_punct(peek_at(p, 2), ")"))
  {
    next(p);
    next(p);
    next(p);
    const Tok* n = peek(p);
    if (n->kind == TK_IDENT && !is_punct(peek2(p), "("))   // (void)p (§3.148)
    {
      int v = find_var(p, n->text);
      if (v < 0 || v >= p->f->nparams)
      {
        vc_fail(n->line, "(void) si scrive su un parametro (MISRA 2.7) o su una chiamata "
                "(MISRA 17.7)");
        return NULL;
      }
      next(p);
      Stmt* s = new_stmt(p, ST_USE, n->line);
      if (!s || expr_end(p, ";")) return NULL;
      s->var = v;
      return s;
    }
    return parse_call_stmt(p, 1);
  }
  if (t->kind == TK_IDENT && in_list(t->text, g_not_vc))
  {
    vc_fail(t->line, "'%s' non e' VC (docs/proposta-vc.md, 4.2)", t->text);
    return NULL;
  }
  if (t->kind == TK_IDENT && !in_list(t->text, g_keywords) && is_punct(peek2(p), "("))
    return parse_call_stmt(p, 0);
  return parse_simple(p, ";", 1);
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
    if (parse_type(p, &type, 0)) return -1;
    t = peek(p);
    if (is_punct(t, ",") || is_punct(t, ")"))
      return vc_fail(t->line, "'%s': i parametri di una dichiarazione hanno un nome "
                     "(MISRA 8.2)", f->name);
    if (parse_name(p, "di un parametro", name, &line)) return -1;
    if (is_punct(peek(p), "["))
      return vc_fail(line, "'%s': un parametro si scrive %s* %s, non %s %s[]", name,
                     vc_type_name(type), name, vc_type_name(type), name);
    if (vc_is_struct(type))
      return vc_fail(line, "'%s': una struttura non si passa per valore: si passa un "
                     "puntatore (%s*)", name, vc_type_name(type));
    if (add_var(p, name, type, line, 1) < 0) return -1;
    ++f->nparams;
    if (!is_punct(peek(p), ",")) return 0;
    next(p);
  }
}

// Due firme della stessa funzione: stesso tipo restituito, stessi parametri,
// con gli stessi nomi (MISRA 8.3).
static int same_signature(const Func* a, const Func* b)
{
  if (a->ret != b->ret || a->nparams != b->nparams) return 0;
  for (int i = 0; i < a->nparams; ++i)
    if (a->vars[i].type != b->vars[i].type ||
        strcmp(a->vars[i].name, b->vars[i].name) != 0) return 0;
  return 1;
}

// Una funzione: la firma, poi ';' (una dichiarazione) o il corpo. La firma si
// legge a parte (p->firma): se il nome c'e' gia', deve combaciare, e la
// funzione resta dov'era nella tabella -- chi l'ha chiamata la nomina per
// indice.
static int parse_func(Parser* p)
{
  const Tok* t = peek(p);
  Func* g = &p->firma;
  memset(g, 0, sizeof *g);
  memset(p->active, 0, sizeof p->active);
  p->nstatic = 0;
  p->f = g;
  g->line = t->line;
  if (parse_type(p, &g->ret, 1)) return -1;
  if (parse_name(p, "di una funzione", g->name, NULL)) return -1;
  if (vc_is_struct(g->ret))
    return vc_fail(g->line, "'%s': una struttura non si restituisce per valore: si "
                   "restituisce un puntatore (%s*)", g->name, vc_type_name(g->ret));
  if (find_global(p, g->name) >= 0 || is_struct_name(p, g->name))
    return vc_fail(g->line, "'%s' e' gia' il nome di una globale o di un tipo", g->name);
  if (expect(p, "(")) return -1;
  if (parse_params(p)) return -1;
  if (expect(p, ")")) return -1;
  int has_body = !is_punct(peek(p), ";");

  int idx = find_func(p, g->name);
  if (idx >= 0)
  {
    Func* old = &p->u->func[idx];
    if (!same_signature(old, g))
      return vc_fail(g->line, "'%s' non combacia con la dichiarazione della riga %d "
                     "(MISRA 8.3)", g->name, old->decl_line);
    if (has_body && old->has_body)
      return vc_fail(g->line, "'%s': gia' definita alla riga %d", g->name, old->line);
  }
  else
  {
    if (p->u->nfunc >= VC_MAX_FUNC)
      return vc_fail(g->line, "troppe funzioni (il tetto e' %d)", VC_MAX_FUNC);
    idx = p->u->nfunc++;
    p->u->func[idx] = *g;
    p->u->func[idx].decl_line = g->line;
  }

  if (!has_body)
  {
    next(p);                              // ;
    return 0;
  }
  // Il corpo si legge nella funzione della tabella, coi parametri della firma
  // appena letta (gli stessi, per same_signature) e la riga della definizione.
  Func* f = &p->u->func[idx];
  int decl_line = f->decl_line;
  *f = *g;
  f->decl_line = decl_line;
  f->has_body  = 1;
  p->f = f;
  char what[VC_NAME + 8];
  snprintf(what, sizeof what, "%s(...)", f->name);
  return parse_block(p, what, &f->body, &f->end_line);
}

// --- le strutture e le globali (§3.131) -------------------------------------

// typedef struct T { campi } T;
// typedef struct T { ... } T; nel file, o in un corpo (in_block, §3.148):
// li' il nome vale fino alla '}' del blocco. Un nome di tipo e' unico nel
// file, anche fra blocchi diversi (MISRA 5.6, 5.7).
static int parse_typedef(Parser* p, int in_block)
{
  const Tok* t = next(p);                 // typedef
  if (!is_ident(peek(p), "struct"))
    return vc_fail(t->line, "'typedef' di un tipo che non e' una struttura: non ancora in vc");
  const Tok* ts = next(p);                // struct
  if (is_punct(peek(p), "{"))
    return vc_fail(ts->line, "la struttura ha un tag uguale al suo nome: "
                   "typedef struct T { ... } T;");
  char name[VC_NAME];
  int line;
  if (parse_name(p, "di una struttura", name, &line)) return -1;
  if (find_func(p, name) >= 0 || find_global(p, name) >= 0)
    return vc_fail(line, "'%s' e' gia' il nome di una funzione o di una globale", name);
  int old = find_struct_any(p, name);
  if (old >= 0 && (in_block || p->u->st[old].block))
    return vc_fail(line, "'%s' e' gia' il nome di un tipo alla riga %d: un tipo ha un nome "
                   "unico nel file (MISRA 5.6, 5.7)", name, p->u->st[old].line);
  if (in_block && check_new_name(p, name, line, 0)) return -1;
  int si = struct_ref(p, name, line);
  if (si < 0) return -1;
  Struct* s = &p->u->st[si];
  s->block = in_block;
  if (s->complete)
    return vc_fail(line, "'%s': gia' definita alla riga %d", name, s->line);
  s->line = line;
  if (expect(p, "{")) return -1;
  while (!is_punct(peek(p), "}"))
  {
    const Tok* ft0 = peek(p);
    if (ft0->kind == TK_EOF)
      return vc_fail(ft0->line, "'%s' senza '}'", name);
    Type ft;
    char fname[VC_NAME];
    int fline;
    if (parse_type(p, &ft, 0)) return -1;
    if (ft == TY_BOOL)
      return vc_fail(ft0->line, "'boolean' in una struttura: un boolean in memoria non "
                     "ancora in vc");
    if (vc_is_struct(ft) && !vc_struct_of(ft)->complete)
      return vc_fail(ft0->line, "'%s' dentro '%s': una struttura annidata per valore "
                     "dev'essere gia' definita", vc_type_name(ft), name);
    if (parse_name(p, "di un campo", fname, &fline)) return -1;
    if (is_punct(peek(p), "["))
      return vc_fail(fline, "'%s': un array in una struttura non ancora in vc", fname);
    for (int i = 0; i < s->nfields; ++i)
      if (strcmp(s->field[i].name, fname) == 0)
        return vc_fail(fline, "'%s': due campi con lo stesso nome in '%s'", fname, name);
    if (s->nfields >= VC_MAX_FIELDS)
      return vc_fail(fline, "'%s': troppi campi (il tetto e' %d)", name, VC_MAX_FIELDS);
    Field* fl = &s->field[s->nfields++];
    memcpy(fl->name, fname, VC_NAME);
    fl->type = ft;
    fl->off  = s->size;
    fl->line = fline;
    s->size += vc_size_of(ft);
    if (expect(p, ";")) return -1;
  }
  next(p);                                // }
  if (s->nfields == 0)
    return vc_fail(line, "'%s' non ha campi", name);
  char tdname[VC_NAME];
  if (parse_name(p, "del tipo", tdname, NULL)) return -1;
  if (strcmp(tdname, name) != 0)
    return vc_fail(line, "la struttura ha un tag uguale al suo nome: "
                   "typedef struct T { ... } T;");
  if (expect(p, ";")) return -1;
  s->complete = 1;
  s->typedefd = 1;
  return 0;
}

// La misura di un array globale, [N]: il '[' e' il prossimo token.
static int parse_dim(Parser* p, Type* type, const char* name, int line)
{
  Type el = *type;
  next(p);                                // [
  if (is_punct(peek(p), "]"))
    return vc_fail(line, "'%s': un array ha la sua misura, anche extern (extern T a[N];)",
                   name);
  const Tok* n = next(p);
  if (n->kind != TK_NUM || n->value == 0 || n->value > 0x100000u)
    return vc_fail(line, "'%s': la misura di un array e' una costante fra 1 e %u", name,
                   0x100000u);
  if (expect(p, "]")) return -1;
  if (is_punct(peek(p), "["))
    return vc_fail(line, "'%s': un array di array non ancora in vc", name);
  if (el == TY_VOID)
    return vc_fail(line, "'%s': un array non e' di void", name);
  if (el == TY_BOOL)
    return vc_fail(line, "'%s': un boolean in memoria non ancora in vc", name);
  if (vc_is_struct(el) && !vc_struct_of(el)->complete)
    return vc_fail(line, "'%s': la struttura '%s' non e' definita", name, vc_type_name(el));
  *type = vc_array_of(el, (int)n->value, line);
  return *type < 0 ? -1 : 0;
}

// Una globale: tipo e nome sono letti, il prossimo token e' ';', '=' o '['.
static int parse_global(Parser* p, Type type, const char* name, int line,
                        int is_extern, int is_static)
{
  if (is_punct(peek(p), "[") && parse_dim(p, &type, name, line)) return -1;
  if (type == TY_VOID)
    return vc_fail(line, "'%s': una variabile non e' void", name);
  if (type == TY_BOOL)
    return vc_fail(line, "'%s': un boolean in memoria non ancora in vc", name);
  if (vc_is_struct(type) && !vc_struct_of(type)->complete)
    return vc_fail(line, "'%s': la struttura '%s' non e' definita", name, vc_type_name(type));
  if (is_punct(peek(p), "="))
    return vc_fail(line, "'%s': l'inizializzatore di una globale non ancora in vc (parte "
                   "a zero)", name);
  if (expect(p, ";")) return -1;
  if (find_func(p, name) >= 0 || is_struct_name(p, name))
    return vc_fail(line, "'%s' e' gia' il nome di una funzione o di un tipo", name);
  int g = find_global(p, name);
  if (g >= 0)
  {
    Global* o = &p->u->glob[g];
    if (o->type != type || o->is_static != is_static)
      return vc_fail(line, "'%s' non combacia con la dichiarazione della riga %d", name, o->line);
    if (!is_extern && o->defined)
      return vc_fail(line, "'%s': gia' definita alla riga %d", name, o->line);
    if (!is_extern) o->defined = 1;
    return 0;
  }
  if (p->u->nglob >= VC_MAX_GLOBAL)
    return vc_fail(line, "troppe globali (il tetto e' %d)", VC_MAX_GLOBAL);
  Global* n = &p->u->glob[p->u->nglob++];
  memset(n, 0, sizeof *n);
  memcpy(n->name, name, VC_NAME);
  n->type      = type;
  n->line      = line;
  n->is_static = is_static;
  n->defined   = !is_extern;
  return 0;
}

// Un elemento dell'unita': una struttura, una globale o una funzione. Le
// ultime due cominciano allo stesso modo; le distingue la '(' dopo il nome.
static int parse_top(Parser* p)
{
  const Tok* t = peek(p);
  if (is_ident(t, "typedef")) return parse_typedef(p, 0);
  int is_extern = is_ident(t, "extern"), is_static = is_ident(t, "static");
  if (is_extern || is_static) next(p);
  int start = p->at;
  Type type;
  char name[VC_NAME];
  int line;
  if (parse_type(p, &type, 1) || parse_name(p, "di una funzione o di una globale", name, &line))
    return -1;
  if (is_punct(peek(p), "("))
  {
    if (is_extern || is_static)
      return vc_fail(t->line, "'%s' su una funzione: non ancora in vc", t->text);
    p->at = start;
    return parse_func(p);
  }
  return parse_global(p, type, name, line, is_extern, is_static);
}

int vc_parse(const TokList* toks, Unit* u)
{
  // Il Parser porta una firma intera (le sue variabili): non sta sullo stack.
  static Parser p;
  memset(&p, 0, sizeof p);
  p.t = toks;
  p.u = u;
  u->nfunc = 0;
  u->nexpr = 0;
  u->nstmt = 0;
  u->nst   = 0;
  u->nglob = 0;
  vc_types_begin(u);
  while (peek(&p)->kind != TK_EOF)
    if (parse_top(&p)) return -1;
  return 0;
}
