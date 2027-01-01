// ---------------------------------------------------------------------------
//  leggi.c — il lettore dell'IR: vc x.ir (01/01/2027, §3.140).
//
//      vc x.ir -o x.vasm [--emit-ir f]      vc x.ir --esegui-ir x.casi
//      vc --check x.ir
//
//  Legge il testo che vc --emit-ir scrive (docs/proposta-vc.md, sezione 8,
//  "Il testo dell'IR") e ne fa lo stesso IrUnit dell'abbassamento: dopo, il
//  verificatore, l'interprete e il backend non sanno da dove viene. Serve a
//  provare cio' che nessun .c produce: i casi negativi del verificatore
//  (tests/vc/ir/errori) e, col 3b, il forall.
//
//  IL LETTORE CONTROLLA LA FORMA: le parole, i nomi dichiarati, i numeri. Cio'
//  che la forma lascia scrivere e non e' un IR giusto -- un tipo sbagliato, un
//  temporaneo letto prima di essere scritto, un'etichetta che manca -- lo dice
//  il verificatore, come per l'IR di un .c. Gli errori sono "x.ir:riga:
//  lettore: ...".
//
//  DUE PASSATE. La prima legge la testa (memoria:, global, extern) e le firme
//  delle funzioni, cosi' una call puo' nominare una funzione scritta piu'
//  sotto; la seconda i corpi. L'ordine delle funzioni, esterne comprese, e'
//  quello del file: il backend scrive le .extern in quell'ordine.
//
//  Un temporaneo ha il tipo dove nasce (t1: s33 = ...), e la prima riga che
//  lo scrive lo dice a tutte le altre; il tipo di un confronto viene dagli
//  operandi. t seguito da cifre e' sempre un temporaneo, L seguito da cifre
//  un'etichetta.
//
//  Il forall (§3.142, §3.143) si scrive "forall i: u32 in [a, b)" e si
//  chiude con "endforall"; il corpo rientra di due colonne, ma il lettore non
//  guarda i rientri. L'indice e le var scritte subito dopo il forall sono
//  variabili del giro: un nome si cerca fra quelle che si vedono (della
//  funzione, e dei forall aperti), e una nuova non ne nasconde una che si
//  vede. Un nome che c'e' ma non si vede (l'indice dopo il suo endforall) lo
//  legge lo stesso, e lo ferma il verificatore. Che ogni forall abbia il suo
//  endforall lo dice il verificatore.
//
//  Le locali in memoria (§3.145) si scrivono "local m: 8 byte", una per riga,
//  in testa alla funzione insieme alle var; un nome e' una cosa sola, var o
//  local. "d: ptr = addrlocal m" ne da' l'indirizzo, "copy [a], [b], n"
//  copia n byte da b ad a, senza offset; "zero [a], n" e' { 0 } (§3.148). Un parametro in memoria (§3.146) e'
//  "local n: u32" nella firma: una locale col nome del parametro. Una globale
//  col punto nel nome, f.x, e' la static x di f (§3.147), e si scrive static.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

#define MAX_WORDS   48      // parole in una riga
#define MAX_TEMPS   4096    // per funzione, come il verificatore
#define MAX_OPEN    64      // forall aperti; il tetto vero lo dice il verificatore

static const char* MEMORIA = "memoria: puntatore 4, u32 4, s32 4, allineamento 4";

typedef enum
{
  W_WORD,                   // un nome, un tipo, un'istruzione: lettere, cifre, _ e .
  W_NUM,                    // un numero decimale
  W_PUNCT                   // : = , ( ) [ ] + e i confronti
} WordKind;

typedef struct
{
  WordKind kind;
  char     text[VC_NAME];
  uint64_t value;           // W_NUM
} Word;

// Una riga del testo, gia' divisa in parole, senza il commento.
typedef struct
{
  int         line;
  const char* raw;          // il testo, senza spazi in testa ne' commento
  int         rawlen;
  int         n;
  Word        w[MAX_WORDS];
} Row;

typedef struct
{
  const char* p;
  int         line;
} Cursor;

static IrUnit* g_ir;
static Row     g_row;
static IrType  g_ttype[MAX_TEMPS + 1];   // il tipo di ogni temporaneo della funzione
static int     g_open[MAX_OPEN];         // i forall aperti: la loro riga nella funzione
static int     g_nopen;

static int is_word_char(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_' || c == '.';
}

// La riga dopo il cursore, con almeno una parola: 1; la fine del file: 0.
static int next_row(Cursor* c, Row* r)
{
  while (*c->p)
  {
    const char* s = c->p;
    const char* e = s;
    while (*e && *e != '\n') ++e;
    c->p = *e ? e + 1 : e;
    int line = ++c->line;
    const char* end = s;
    while (end < e && *end != ';') ++end;   // il commento fino in fondo
    while (s < end && (*s == ' ' || *s == '\t')) ++s;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) --end;
    r->line = line;
    r->raw = s;
    r->rawlen = (int)(end - s);
    r->n = 0;
    for (const char* q = s; q < end;)
    {
      if (*q == ' ' || *q == '\t') { ++q; continue; }
      if (r->n == MAX_WORDS) return vc_fail(line, "lettore: piu' di %d parole in una riga", MAX_WORDS);
      Word* w = &r->w[r->n++];
      w->value = 0;
      if (is_word_char(*q))
      {
        int k = 0;
        while (q < end && is_word_char(*q))
        {
          if (k == VC_NAME - 1) return vc_fail(line, "lettore: un nome di %d caratteri o piu'", VC_NAME);
          w->text[k++] = *q++;
        }
        w->text[k] = '\0';
        w->kind = W_WORD;
        if (w->text[0] >= '0' && w->text[0] <= '9')
        {
          w->kind = W_NUM;
          for (int i = 0; i < k; ++i)
          {
            char d = w->text[i];
            if (d < '0' || d > '9') return vc_fail(line, "lettore: '%s' non e' un numero", w->text);
            if (w->value > (UINT64_MAX - (uint64_t)(d - '0')) / 10)
              return vc_fail(line, "lettore: '%s' non sta in 64 bit", w->text);
            w->value = w->value * 10 + (uint64_t)(d - '0');
          }
        }
        continue;
      }
      static const char* two[] = { "==", "!=", "<=", ">=" };
      int k = 0;
      for (int i = 0; i < 4; ++i)
        if (q + 1 < end && q[0] == two[i][0] && q[1] == two[i][1]) k = 2;
      if (!k && strchr(":=,()[]+<>", *q)) k = 1;
      if (!k) return vc_fail(line, "lettore: il carattere '%c' non e' dell'IR", *q);
      memcpy(w->text, q, (size_t)k);
      w->text[k] = '\0';
      w->kind = W_PUNCT;
      q += k;
    }
    if (r->n) return 1;
  }
  return 0;
}

static int is(const Row* r, int i, const char* text)
{
  return i < r->n && strcmp(r->w[i].text, text) == 0 && r->w[i].kind != W_NUM;
}

static int expect(const Row* r, int i, const char* text)
{
  if (is(r, i, text)) return 0;
  return vc_fail(r->line, "lettore: ci vuole '%s'%s%s", text, i < r->n ? " al posto di " : "",
                 i < r->n ? r->w[i].text : "");
}

static int is_end(const Row* r, int i)
{
  if (i == r->n) return 1;
  vc_fail(r->line, "lettore: la riga continua dopo l'istruzione, con '%s'", r->w[i].text);
  return 0;
}

// Una parola fatta di `c` e cifre, come t12 o L3: il numero, o -1.
static int numbered(const Row* r, int i, char c)
{
  if (i >= r->n || r->w[i].kind != W_WORD || r->w[i].text[0] != c || !r->w[i].text[1]) return -1;
  long v = 0;
  for (const char* s = r->w[i].text + 1; *s; ++s)
  {
    if (*s < '0' || *s > '9') return -1;
    if (v > 100000000L) return 100000000;
    v = v * 10 + (*s - '0');
  }
  return (int)v;
}

static int name_at(const Row* r, int i, char* out)
{
  if (i >= r->n || r->w[i].kind != W_WORD)
    return vc_fail(r->line, "lettore: ci vuole un nome%s%s", i < r->n ? " al posto di " : "",
                   i < r->n ? r->w[i].text : "");
  memcpy(out, r->w[i].text, VC_NAME);
  return 0;
}

static int type_at(const Row* r, int i, IrType* t)
{
  const char* s = i < r->n ? r->w[i].text : "";
  if (strcmp(s, "ptr") == 0)  { t->kind = IK_PTR;  t->bits = 0; return 0; }
  if (strcmp(s, "bool") == 0) { t->kind = IK_BOOL; t->bits = 0; return 0; }
  if ((s[0] == 'u' || s[0] == 's') && s[1] >= '1' && s[1] <= '9')
  {
    int bits = 0;
    const char* q = s + 1;
    while (*q >= '0' && *q <= '9' && bits <= 64) bits = bits * 10 + (*q++ - '0');
    if (!*q && bits >= 1 && bits <= 64)
    {
      t->kind = s[0] == 'u' ? IK_U : IK_S;
      t->bits = bits;
      return 0;
    }
  }
  return vc_fail(r->line, "lettore: '%s' non e' un tipo dell'IR (u32, s33, ptr, bool...)", s);
}

static int find_func(const char* name)
{
  for (int i = 0; i < g_ir->nfname; ++i)
    if (strcmp(g_ir->fname[i], name) == 0) return i;
  return -1;
}

static int find_glob(const char* name)
{
  for (int i = 0; i < g_ir->nglob; ++i)
    if (strcmp(g_ir->gname[i], name) == 0) return i;
  return -1;
}

// --- la prima passata: la testa e le firme ----------------------------------

// global g: 48 byte[, static]   extern global g: 12 byte
static int read_global(const Row* r, int i, int defined)
{
  if (g_ir->nglob == VC_MAX_GLOBAL)
    return vc_fail(r->line, "lettore: piu' di %d globali", VC_MAX_GLOBAL);
  int g = g_ir->nglob;
  if (name_at(r, i, g_ir->gname[g])) return -1;
  if (find_glob(g_ir->gname[g]) >= 0)
    return vc_fail(r->line, "lettore: la globale '%s' e' gia' scritta", g_ir->gname[g]);
  if (expect(r, i + 1, ":")) return -1;
  if (i + 2 >= r->n || r->w[i + 2].kind != W_NUM || r->w[i + 2].value == 0 ||
      r->w[i + 2].value % 4 || r->w[i + 2].value > 16 * 1024 * 1024)
    return vc_fail(r->line, "lettore: la misura di una globale e' un multiplo di 4 byte");
  if (expect(r, i + 3, "byte")) return -1;
  g_ir->gsize[g]    = (int)r->w[i + 2].value;
  g_ir->gdefined[g] = defined;
  g_ir->gstatic[g]  = 0;
  i += 4;
  if (defined && is(r, i, ","))
  {
    if (expect(r, i + 1, "static")) return -1;
    g_ir->gstatic[g] = 1;
    i += 2;
  }
  if (!is_end(r, i)) return -1;
  if (strchr(g_ir->gname[g], '.') && !g_ir->gstatic[g])   // §3.147
    return vc_fail(r->line, "lettore: '%s' e' la static di una funzione (il punto nel "
                   "nome): si scrive , static", g_ir->gname[g]);
  ++g_ir->nglob;
  return 0;
}

// func f(a: u32, b: ptr): u32    extern func f(u32, ptr): u32
// La firma va in fname/fpar/fret; per una funzione col corpo, i parametri
// anche in `f` (NULL per un'esterna).
static int read_signature(const Row* r, int i, IrFunc* f)
{
  if (g_ir->nfname == VC_MAX_FUNC)
    return vc_fail(r->line, "lettore: piu' di %d funzioni", VC_MAX_FUNC);
  int k = g_ir->nfname;
  if (name_at(r, i, g_ir->fname[k])) return -1;
  if (find_func(g_ir->fname[k]) >= 0)
    return vc_fail(r->line, "lettore: la funzione '%s' e' gia' scritta", g_ir->fname[k]);
  if (expect(r, ++i, "(")) return -1;
  int np = 0;
  ++i;
  while (!is(r, i, ")"))
  {
    if (np && expect(r, i++, ",")) return -1;
    if (np == VC_MAX_PARAM)
      return vc_fail(r->line, "lettore: piu' di %d parametri", VC_MAX_PARAM);
    int in_mem = f && is(r, i, "local") && !is(r, i + 1, ":");
    if (in_mem) ++i;
    if (f)
    {
      Var* v = &f->vars[np];
      if (name_at(r, i, v->name)) return -1;
      if (numbered(r, i, 't') >= 0)
        return vc_fail(r->line, "lettore: '%s' e' il nome di un temporaneo, non di una variabile",
                       v->name);
      for (int j = 0; j < np; ++j)
        if (strcmp(f->vars[j].name, v->name) == 0)
          return vc_fail(r->line, "lettore: il parametro '%s' e' scritto due volte", v->name);
      v->type = TY_UINT32;                  // il tipo di VC non c'e': conta vty
      v->line = r->line;
      if (expect(r, i + 1, ":")) return -1;
      i += 2;
    }
    if (type_at(r, i, &g_ir->fpar[k][np])) return -1;
    if (f) f->vty[np] = g_ir->fpar[k][np];
    if (in_mem)                             // la locale col nome del parametro
    {
      IrType t = g_ir->fpar[k][np];
      if (!(t.kind == IK_PTR || ((t.kind == IK_U || t.kind == IK_S) && t.bits == 32)))
        return vc_fail(r->line, "lettore: un parametro in memoria e' u32, s32 o ptr");
      if (f->nlocals == VC_MAX_LOCALS)
        return vc_fail(r->line, "lettore: piu' di %d locali in %s", VC_MAX_LOCALS,
                       g_ir->fname[k]);
      memcpy(f->lname[f->nlocals], f->vars[np].name, VC_NAME);
      f->lsize[f->nlocals] = 4;
      f->vloc[np] = ++f->nlocals;
    }
    ++np;
    ++i;
  }
  ++i;
  g_ir->fret[k].kind = IK_NONE;
  g_ir->fret[k].bits = 0;
  if (is(r, i, ":"))
  {
    if (type_at(r, i + 1, &g_ir->fret[k])) return -1;
    i += 2;
  }
  if (!is_end(r, i)) return -1;
  g_ir->fnpar[k] = np;
  g_ir->fbody[k] = f != NULL;
  g_ir->ffunc[k] = -1;
  if (f)
  {
    memcpy(f->name, g_ir->fname[k], VC_NAME);
    f->nparams = np;
    f->nvars   = np;
    f->ret     = g_ir->fret[k];
  }
  ++g_ir->nfname;
  return 0;
}

static int read_head(const char* src)
{
  Cursor c = { src, 0 };
  int first = 1, in_func = 0, func_line = 0;
  for (;;)
  {
    int got = next_row(&c, &g_row);
    if (got < 0) return -1;
    if (!got) break;
    Row* r = &g_row;
    if (first)
    {
      first = 0;
      if (!is(r, 0, "memoria"))
        return vc_fail(r->line, "lettore: il file comincia con la riga '%s'", MEMORIA);
      if (r->rawlen != (int)strlen(MEMORIA) || strncmp(r->raw, MEMORIA, (size_t)r->rawlen))
        return vc_fail(r->line, "lettore: vc conosce solo '%s'", MEMORIA);
      continue;
    }
    if (in_func)
    {
      if (is(r, 0, "endfunc")) in_func = 0;
      else if (is(r, 0, "func"))
        return vc_fail(r->line, "lettore: una func dentro un'altra: manca l'endfunc della riga %d",
                       func_line);
      continue;
    }
    if (is(r, 0, "global"))
    {
      if (read_global(r, 1, 1)) return -1;
    }
    else if (is(r, 0, "extern") && is(r, 1, "global"))
    {
      if (read_global(r, 2, 0)) return -1;
    }
    else if (is(r, 0, "extern") && is(r, 1, "func"))
    {
      if (read_signature(r, 2, NULL)) return -1;
    }
    else if (is(r, 0, "func"))
    {
      if (g_ir->nfunc == VC_MAX_FUNC)
        return vc_fail(r->line, "lettore: piu' di %d funzioni", VC_MAX_FUNC);
      IrFunc* f = &g_ir->func[g_ir->nfunc];
      memset(f, 0, sizeof *f);
      if (read_signature(r, 1, f)) return -1;
      g_ir->ffunc[g_ir->nfname - 1] = g_ir->nfunc++;
      in_func = 1;
      func_line = r->line;
    }
    else
      return vc_fail(r->line, "lettore: '%s': fuori da una funzione ci sono solo global, extern "
                     "e func", r->w[0].text);
  }
  if (first) return vc_fail(1, "lettore: il file comincia con la riga '%s'", MEMORIA);
  if (in_func) return vc_fail(func_line, "lettore: la funzione non ha il suo endfunc");
  return 0;
}

// --- la seconda passata: i corpi --------------------------------------------

typedef struct
{
  const Row* r;
  IrFunc*    f;
  int        i;             // la parola che si legge
} Reader;

static int temp_at(Reader* x, int* n)
{
  *n = numbered(x->r, x->i, 't');
  if (*n == 0) return vc_fail(x->r->line, "lettore: t0: i temporanei partono da t1");
  if (*n > MAX_TEMPS)
    return vc_fail(x->r->line, "lettore: %s: oltre t%d", x->r->w[x->i].text, MAX_TEMPS);
  if (*n > x->f->ntemps) x->f->ntemps = *n;
  return 0;
}

static int label_at(Reader* x, int* l)
{
  *l = numbered(x->r, x->i, 'L');
  if (*l < 1)
    return vc_fail(x->r->line, "lettore: ci vuole un'etichetta, L1, L2...%s%s",
                   x->i < x->r->n ? " al posto di " : "", x->i < x->r->n ? x->r->w[x->i].text : "");
  if (*l > VC_MAX_IR) return vc_fail(x->r->line, "lettore: L%d: oltre L%d", *l, VC_MAX_IR);
  if (*l > g_ir->nlabels) g_ir->nlabels = *l;
  ++x->i;
  return 0;
}

// La variabile k si vede qui? Della funzione, o del giro di un forall aperto.
static int visible(const IrFunc* f, int k)
{
  for (int i = 0; i < g_nopen; ++i)
    if (f->vscope[k] == g_open[i] + 1) return 1;
  return f->vscope[k] == 0;
}

// La variabile col nome dato: quella che si vede; se nessuna si vede e
// only_visible e' 0, l'ultima scritta (la ferma il verificatore); o -1.
static int find_var(const IrFunc* f, const char* name, int only_visible)
{
  int any = -1;
  for (int k = 0; k < f->nvars; ++k)
    if (strcmp(f->vars[k].name, name) == 0)
    {
      if (visible(f, k)) return k;
      any = k;
    }
  return only_visible ? -1 : any;
}

static int find_local(const IrFunc* f, const char* name)
{
  for (int k = 0; k < f->nlocals; ++k)
    if (strcmp(f->lname[k], name) == 0) return k;
  return -1;
}

// Una variabile nuova, della funzione o del giro (scope, come IrFunc.vscope).
static int new_var(const Row* r, int i, IrFunc* f, int scope, IrType t)
{
  if (f->nvars == VC_MAX_VARS)
    return vc_fail(r->line, "lettore: piu' di %d variabili in %s", VC_MAX_VARS, f->name);
  Var* v = &f->vars[f->nvars];
  if (name_at(r, i, v->name)) return -1;
  if (numbered(r, i, 't') >= 0)
    return vc_fail(r->line, "lettore: '%s' e' il nome di un temporaneo, non di una variabile",
                   v->name);
  if (find_local(f, v->name) >= 0)
    return vc_fail(r->line, "lettore: '%s' e' gia' una locale di %s", v->name, f->name);
  int old = find_var(f, v->name, 1);
  if (old >= 0 && f->vscope[old] == scope)
    return vc_fail(r->line, "lettore: la variabile '%s' e' scritta due volte", v->name);
  if (old >= 0)
    return vc_fail(r->line, "lettore: '%s' nasconde la variabile della riga %d", v->name,
                   f->vars[old].line);
  v->type = TY_UINT32;
  v->line = r->line;
  f->vty[f->nvars] = t;
  f->vscope[f->nvars] = scope;
  return f->nvars++;
}

// Un operando: un numero, un temporaneo, una variabile della funzione.
static int val_at(Reader* x, Val* v)
{
  const Row* r = x->r;
  memset(v, 0, sizeof *v);
  if (x->i >= r->n) return vc_fail(r->line, "lettore: manca un operando");
  const Word* w = &r->w[x->i];
  if (w->kind == W_NUM)
  {
    v->kind = VA_CONST;
    v->value = w->value;
    ++x->i;
    return 0;
  }
  if (w->kind == W_WORD && numbered(r, x->i, 't') >= 0)
  {
    v->kind = VA_TEMP;
    if (temp_at(x, &v->n)) return -1;
    ++x->i;
    return 0;
  }
  int k = w->kind == W_WORD ? find_var(x->f, w->text, 0) : -1;
  if (k >= 0)
  {
    v->kind = VA_VAR;
    v->n = k;
    ++x->i;
    return 0;
  }
  return vc_fail(r->line, "lettore: '%s' non e' una variabile di %s", w->text, x->f->name);
}

// Il tipo di un operando per il confronto: nessuno per una costante.
static IrType val_type(const Reader* x, Val v)
{
  IrType none = { IK_NONE, 0 };
  if (v.kind == VA_TEMP) return g_ttype[v.n];
  if (v.kind == VA_VAR)  return x->f->vty[v.n];
  return none;
}

static int cmp_at(Reader* x, Cmp* c)
{
  static const char* text[] = { "==", "!=", "<", "<=", ">", ">=" };
  for (int k = 0; k < 6; ++k)
    if (is(x->r, x->i, text[k]))
    {
      *c = (Cmp)k;
      ++x->i;
      return 0;
    }
  return vc_fail(x->r->line, "lettore: ci vuole un confronto (== != < <= > >=)");
}

// a cmp b: il tipo del confronto e' quello dell'operando che ne ha uno
static int compare_at(Reader* x, IrOp* o)
{
  if (val_at(x, &o->a) || cmp_at(x, &o->cmp) || val_at(x, &o->b)) return -1;
  o->cty = val_type(x, o->a);
  if (o->cty.kind == IK_NONE) o->cty = val_type(x, o->b);
  return 0;
}

// [a] o [a + k]
static int mem_at(Reader* x, IrOp* o)
{
  if (expect(x->r, x->i++, "[") || val_at(x, &o->a)) return -1;
  o->off = 0;
  if (is(x->r, x->i, "+"))
  {
    ++x->i;
    if (x->i >= x->r->n || x->r->w[x->i].kind != W_NUM || x->r->w[x->i].value > 0x7FFFFFFF)
      return vc_fail(x->r->line, "lettore: dopo '+' ci vuole un numero");
    o->off = (int)x->r->w[x->i++].value;
  }
  return expect(x->r, x->i++, "]");
}

// call f(a, b)
static int call_at(Reader* x, IrOp* o)
{
  char name[VC_NAME];
  if (name_at(x->r, x->i, name)) return -1;
  o->op = IR_CALL;
  o->callee = find_func(name);
  if (o->callee < 0) return vc_fail(x->r->line, "lettore: '%s' non e' una funzione del file", name);
  if (expect(x->r, ++x->i, "(")) return -1;
  ++x->i;
  o->nargs = 0;
  while (!is(x->r, x->i, ")"))
  {
    if (o->nargs && expect(x->r, x->i++, ",")) return -1;
    if (o->nargs == VC_MAX_PARAM)
      return vc_fail(x->r->line, "lettore: piu' di %d argomenti", VC_MAX_PARAM);
    if (val_at(x, &o->args[o->nargs++])) return -1;
  }
  ++x->i;
  return 0;
}

// "wrap.u32" -> il tipo dopo il punto, se la parola comincia con `op.`
static int suffix_type(Reader* x, const char* op, IrType* t, int* has)
{
  size_t n = strlen(op);
  const char* s = x->i < x->r->n ? x->r->w[x->i].text : "";
  *has = x->i < x->r->n && x->r->w[x->i].kind == W_WORD && strncmp(s, op, n) == 0 && s[n] == '.';
  if (!*has) return 0;
  Row one = *x->r;                          // il tipo come parola a se'
  memcpy(one.w[x->i].text, s + n + 1, VC_NAME - n - 1);
  return type_at(&one, x->i, t);
}

// Il lato destro di d = ...: dty e' il tipo della destinazione.
static int rhs_at(Reader* x, IrOp* o, IrType dty, int temp_dest)
{
  const Row* r = x->r;
  int has;
  IrType t;
  o->ty = dty;
  if (x->i + 1 == r->n)                     // un operando solo: la copia
  {
    o->op = IR_MOV;
    return val_at(x, &o->a);
  }
  const char* w = x->i < r->n ? r->w[x->i].text : "";
  if (is(r, x->i, "add") || is(r, x->i, "sub") || is(r, x->i, "mul"))
  {
    o->op = w[0] == 'a' ? IR_ADD : w[0] == 's' ? IR_SUB : IR_MUL;
    ++x->i;
    return val_at(x, &o->a) || expect(r, x->i++, ",") || val_at(x, &o->b);
  }
  if (is(r, x->i, "set"))
  {
    o->op = IR_SET;
    ++x->i;
    return compare_at(x, o);
  }
  if (is(r, x->i, "call"))
  {
    ++x->i;
    return call_at(x, o);
  }
  if (is(r, x->i, "addrlocal"))
  {
    char name[VC_NAME];
    o->op = IR_ADDRLOCAL;
    if (name_at(r, ++x->i, name)) return -1;
    o->sym = find_local(x->f, name);
    if (o->sym < 0) return vc_fail(r->line, "lettore: '%s' non e' una locale di %s", name,
                                   x->f->name);
    ++x->i;
    return 0;
  }
  if (is(r, x->i, "addr"))
  {
    char name[VC_NAME];
    o->op = IR_ADDR;
    if (name_at(r, ++x->i, name)) return -1;
    o->sym = find_glob(name);
    if (o->sym < 0) return vc_fail(r->line, "lettore: '%s' non e' una globale del file", name);
    ++x->i;
    return 0;
  }
  // wrap.T e load.T: il tipo e' nel nome, e quello della destinazione deve
  // essere lo stesso
  if (suffix_type(x, "wrap", &t, &has)) return -1;
  if (has) o->op = IR_WRAP;
  else
  {
    if (suffix_type(x, "load", &t, &has)) return -1;
    if (has) o->op = IR_LOAD;
  }
  if (has)
  {
    if (temp_dest && !(t.kind == dty.kind && t.bits == dty.bits))
      return vc_fail(r->line, "lettore: la destinazione e' scritta %s, e %s da' %s",
                     vc_ir_type_name(dty), w, vc_ir_type_name(t));
    o->ty = t;
    ++x->i;
    return o->op == IR_WRAP ? val_at(x, &o->a) : mem_at(x, o);
  }
  return vc_fail(r->line, "lettore: '%s' non e' un'istruzione dell'IR", w);
}

// Una riga del corpo: un'etichetta, un'istruzione.
static int read_op(const Row* r, IrFunc* f, IrOp* o)
{
  Reader x = { r, f, 0 };
  memset(o, 0, sizeof *o);
  o->d.kind = VA_CONST;                     // nessuna destinazione
  o->a.kind = VA_CONST;
  o->b.kind = VA_CONST;
  o->line = r->line;
  IrType t;
  int has;
  if (numbered(r, 0, 'L') >= 0 && r->n == 2 && is(r, 1, ":"))
  {
    o->op = IR_LABEL;
    return label_at(&x, &o->label);
  }
  if (numbered(r, 0, 't') >= 0)
  {
    o->d.kind = VA_TEMP;
    if (temp_at(&x, &o->d.n)) return -1;
    if (!is(r, 1, ":"))
      return vc_fail(r->line, "lettore: %s nasce senza tipo: si scrive %s: T = ...", r->w[0].text,
                     r->w[0].text);
    if (type_at(r, 2, &t) || expect(r, 3, "=")) return -1;
    x.i = 4;
    return rhs_at(&x, o, t, 1) || !is_end(r, x.i);
  }
  if (is(r, 1, "="))
  {
    if (val_at(&x, &o->d)) return -1;
    if (o->d.kind != VA_VAR) return vc_fail(r->line, "lettore: si assegna a una variabile o a un temporaneo");
    ++x.i;
    return rhs_at(&x, o, f->vty[o->d.n], 0) || !is_end(r, x.i);
  }
  if (is(r, 0, "forall"))                   // forall i: u32 in [a, b)
  {
    // gli estremi prima: l'indice nasce dopo, e non si vede negli estremi
    o->op = IR_FORALL;
    x.i = 5;
    if (expect(r, 2, ":") || type_at(r, 3, &o->ty) || expect(r, 4, "in") ||
        expect(r, x.i++, "[") || val_at(&x, &o->a) || expect(r, x.i++, ",") ||
        val_at(&x, &o->b) || expect(r, x.i++, ")") || !is_end(r, x.i))
      return -1;
    int pos = g_ir->nops - f->first;
    int n = new_var(r, 1, f, pos + 1, o->ty);
    if (n < 0) return -1;
    o->d.kind = VA_VAR;
    o->d.n = n;
    if (g_nopen == MAX_OPEN) return vc_fail(r->line, "lettore: piu' di %d forall aperti", MAX_OPEN);
    g_open[g_nopen++] = pos;
    return 0;
  }
  if (is(r, 0, "endforall"))
  {
    o->op = IR_ENDFORALL;
    if (g_nopen) --g_nopen;
    return !is_end(r, 1);
  }
  if (is(r, 0, "goto"))
  {
    o->op = IR_JMP;
    x.i = 1;
    return label_at(&x, &o->label) || !is_end(r, x.i);
  }
  if (is(r, 0, "if"))
  {
    o->op = IR_BR;
    x.i = 1;
    return compare_at(&x, o) || expect(r, x.i++, "goto") || label_at(&x, &o->label) ||
           !is_end(r, x.i);
  }
  if (suffix_type(&x, "store", &t, &has)) return -1;
  if (has)
  {
    o->op = IR_STORE;
    o->ty = t;
    x.i = 1;
    return mem_at(&x, o) || expect(r, x.i++, ",") || val_at(&x, &o->b) || !is_end(r, x.i);
  }
  if (is(r, 0, "zero"))                     // zero [a], n (§3.148)
  {
    o->op = IR_ZERO;
    x.i = 1;
    if (expect(r, x.i++, "[") || val_at(&x, &o->a) || expect(r, x.i++, "]") ||
        expect(r, x.i++, ","))
      return -1;
    if (x.i >= r->n || r->w[x.i].kind != W_NUM || r->w[x.i].value > 16 * 1024 * 1024)
      return vc_fail(r->line, "lettore: zero vuole il numero dei byte");
    o->off = (int)r->w[x.i++].value;
    return !is_end(r, x.i);
  }
  if (is(r, 0, "copy"))                     // copy [a], [b], n
  {
    o->op = IR_COPY;
    x.i = 1;
    if (expect(r, x.i++, "[") || val_at(&x, &o->a) || expect(r, x.i++, "]") ||
        expect(r, x.i++, ",") || expect(r, x.i++, "[") || val_at(&x, &o->b) ||
        expect(r, x.i++, "]") || expect(r, x.i++, ","))
      return -1;
    if (x.i >= r->n || r->w[x.i].kind != W_NUM || r->w[x.i].value > 16 * 1024 * 1024)
      return vc_fail(r->line, "lettore: copy vuole il numero dei byte");
    o->off = (int)r->w[x.i++].value;
    return !is_end(r, x.i);
  }
  if (is(r, 0, "call"))
  {
    x.i = 1;
    if (call_at(&x, o)) return -1;
    o->ty = g_ir->fret[o->callee];          // come l'abbassamento: il tipo restituito
    return !is_end(r, x.i);
  }
  if (is(r, 0, "ret"))
  {
    if (r->n == 1)
    {
      o->op = IR_RET_VOID;
      return 0;
    }
    o->op = IR_RET;
    x.i = 1;
    return val_at(&x, &o->a) || !is_end(r, x.i);
  }
  return vc_fail(r->line, "lettore: '%s' non e' un'istruzione dell'IR", r->w[0].text);
}

// var a: u32, b: ptr; scope come IrFunc.vscope
static int read_vars(const Row* r, IrFunc* f, int scope)
{
  int i = 1;
  for (;;)
  {
    IrType t;
    if (expect(r, i + 1, ":") || type_at(r, i + 2, &t) || new_var(r, i, f, scope, t) < 0)
      return -1;
    i += 3;
    if (i == r->n) return 0;
    if (expect(r, i++, ",")) return -1;
  }
}

// local m: 8 byte
static int read_local(const Row* r, IrFunc* f)
{
  if (f->nlocals == VC_MAX_LOCALS)
    return vc_fail(r->line, "lettore: piu' di %d locali in %s", VC_MAX_LOCALS, f->name);
  char* name = f->lname[f->nlocals];
  if (name_at(r, 1, name)) return -1;
  if (numbered(r, 1, 't') >= 0)
    return vc_fail(r->line, "lettore: '%s' e' il nome di un temporaneo, non di una locale", name);
  if (find_local(f, name) >= 0)
    return vc_fail(r->line, "lettore: la locale '%s' e' scritta due volte", name);
  if (find_var(f, name, 0) >= 0)
    return vc_fail(r->line, "lettore: '%s' e' gia' una variabile di %s", name, f->name);
  if (expect(r, 2, ":")) return -1;
  if (r->n < 4 || r->w[3].kind != W_NUM || r->w[3].value == 0 || r->w[3].value % 4 ||
      r->w[3].value > 64 * 1024)
    return vc_fail(r->line, "lettore: la misura di una locale e' un multiplo di 4 byte");
  if (expect(r, 4, "byte") || !is_end(r, 5)) return -1;
  f->lsize[f->nlocals++] = (int)r->w[3].value;
  return 0;
}

static int read_body(Cursor* start, IrFunc* f)
{
  // prima i tipi dei temporanei, dalle righe che li scrivono: un confronto
  // puo' leggerne uno scritto piu' sotto (dopo un salto in avanti)
  for (int t = 0; t <= MAX_TEMPS; ++t) g_ttype[t].kind = IK_NONE;
  Cursor c = *start;
  for (;;)
  {
    int got = next_row(&c, &g_row);
    if (got <= 0) return -1;                // la prima passata ha visto l'endfunc
    if (is(&g_row, 0, "endfunc")) break;
    int n = numbered(&g_row, 0, 't');
    IrType t;
    if (n >= 1 && n <= MAX_TEMPS && is(&g_row, 1, ":") && g_ttype[n].kind == IK_NONE &&
        type_at(&g_row, 2, &t) == 0)
      g_ttype[n] = t;
  }

  f->first = g_ir->nops;
  g_nopen = 0;
  int started = 0, var_scope = 0;           // var_scope: subito dopo un forall, il suo
  for (;;)
  {
    if (next_row(start, &g_row) <= 0) return -1;
    const Row* r = &g_row;
    if (is(r, 0, "endfunc")) break;
    if (is(r, 0, "var"))
    {
      if (started && !var_scope)
        return vc_fail(r->line, "lettore: le var stanno in testa alla funzione o al corpo di un "
                       "forall");
      if (read_vars(r, f, var_scope)) return -1;
      continue;
    }
    if (is(r, 0, "local"))
    {
      if (started) return vc_fail(r->line, "lettore: le local stanno in testa alla funzione");
      if (read_local(r, f)) return -1;
      continue;
    }
    started = 1;
    if (g_ir->nops == VC_MAX_IR) return vc_fail(r->line, "lettore: piu' di %d istruzioni", VC_MAX_IR);
    IrOp* o = &g_ir->op[g_ir->nops];
    if (read_op(r, f, o)) return -1;
    var_scope = o->op == IR_FORALL ? g_ir->nops - f->first + 1 : 0;
    ++g_ir->nops;
  }
  f->nops = g_ir->nops - f->first;
  return 0;
}

int vc_read_ir(const char* src, IrUnit* ir)
{
  g_ir = ir;
  ir->nfunc   = 0;
  ir->nops    = 0;
  ir->nlabels = 0;
  ir->nfname  = 0;
  ir->nglob   = 0;
  if (read_head(src)) return -1;

  // i corpi, nell'ordine delle func
  Cursor c = { src, 0 };
  int k = 0;
  for (;;)
  {
    int got = next_row(&c, &g_row);
    if (got < 0) return -1;
    if (!got) break;
    if (!is(&g_row, 0, "func")) continue;
    if (read_body(&c, &ir->func[k++])) return -1;
  }
  return 0;
}
