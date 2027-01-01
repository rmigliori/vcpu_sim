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
//    condizione intera di if e while. Il motivo, dal 28/12 (§3.131): il
//    risultato di una chiamata non sopravvive a un'altra, cosi' nessun
//    temporaneo attraversa una chiamata
//    il risultato non si ignora: (void)f(x) se e' voluto           MISRA 17.7
//    la ricorsione si rifiuta, anche indiretta (4.2). Fra file diversi vc
//    non la vede: e' una funzione esterna, e il suo corpo e' altrove
//
//  E due del C: una funzione che restituisce un valore non arriva in fondo
//  senza return (6.9.1, 6.8.6.4), e una void non ne restituisce. Il primo
//  controllo e' prudente: conta solo un return in fondo al blocco, o un
//  if/else con un return in fondo a tutti e due i rami. Un while non basta,
//  anche quando la condizione e' TRUE.
//
//  Quelle delle strutture e dei puntatori, decise il 28/12 (§3.131; quelle
//  della sintassi stanno in parse.c):
//
//    una struttura si usa per puntatore, o un suo campo: il suo valore
//    intero non va in un operatore, in un return, in un argomento. Dal
//    §3.146 la copia intera: una locale struttura nasce con una copia, e
//    dst = src fra due strutture dello STESSO tipo
//    NULL e' l'unica costante puntatore nullo                      MISRA 11.9
//    fra puntatori si converte solo una struttura nel suo primo
//    campo, e indietro, anche a catena (4.3a)                       MISRA 11.3
//    niente puntatore <-> numero                                    MISRA 11.4
//    == e != fra puntatori dello stesso tipo, o con NULL
//    niente aritmetica sui puntatori (4.3c)                         MISRA 18.4
//    & su una globale, un campo, un elemento, una locale o un parametro
//    (§3.146: la locale va in memoria); su un boolean no, un boolean in
//    memoria e' un byte
//
//  Quelle degli array e del for, decise il 28/12 (§3.132, §3.133):
//
//    a[i] solo su un array (4.3c); l'indice e' uint32 o sint32; costante,
//    sta sotto la misura. Un indice variabile fuori e' di chi scrive
//    il nome dell'array da solo vale &a[0], come in C; un array non si
//    assegna, e &a si scrive &a[0]
//    x++ e x-- su un intero; su un puntatore non ancora (4.3c)
//    < <= > >= fra puntatori dello stesso tipo, senza segno. Che puntino
//    nello stesso array e' di chi scrive                            MISRA 18.3
//    la condizione del for e' boolean, come quella di if e while
//
//  L'ORDINE con una chiamata a destra di un assegnamento non e' una regola
//  di vc: in `current->state = f(a)` il C non dice se current si legge prima
//  o dopo la chiamata, e un programma che ne dipende ha un baco suo
//  (MISRA 13.2, una regola per chi scrive). vc fa prima la chiamata:
//  lower.c.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <stdio.h>
#include <string.h>

static Unit* g_unit;

// --- la tabella dei tipi (§3.131) -------------------------------------------

void vc_types_begin(Unit* u)
{
  g_unit = u;
  memset(u->types, 0, sizeof u->types);
  u->ntypes = TY_FIRST;
}

// Un tipo derivato: lo stesso se c'e' gia', se no uno nuovo.
static Type derived(TypeClass cls, Type to, int st, int n, int line)
{
  for (int i = TY_FIRST; i < g_unit->ntypes; ++i)
  {
    const TypeInfo* t = &g_unit->types[i];
    if (t->cls == cls && t->to == to && t->st == st && t->n == n) return i;
  }
  if (g_unit->ntypes >= VC_MAX_TYPES)
    return vc_fail(line, "troppi tipi (il tetto e' %d)", VC_MAX_TYPES);
  TypeInfo* t = &g_unit->types[g_unit->ntypes];
  t->cls = cls;
  t->to  = to;
  t->st  = st;
  t->n   = n;
  return g_unit->ntypes++;
}

Type vc_ptr_to(Type t, int line)
{
  return derived(TC_PTR, t, 0, 0, line);
}

Type vc_struct_type(int st, int line)
{
  return derived(TC_STRUCT, 0, st, 0, line);
}

Type vc_array_of(Type t, int n, int line)
{
  return derived(TC_ARRAY, t, 0, n, line);
}

int vc_is_array(Type t)
{
  return t >= TY_FIRST && g_unit->types[t].cls == TC_ARRAY;
}

int vc_array_len(Type t)
{
  return g_unit->types[t].n;
}

// uint32 e sint32 sono una parola; un puntatore VC_PTR_SIZE byte (sezione
// 3); una struttura la somma dei campi, tutti a parole oggi; un array n
// elementi.
int vc_size_of(Type t)
{
  if (vc_is_ptr(t)) return VC_PTR_SIZE;
  if (vc_is_struct(t)) return g_unit->st[g_unit->types[t].st].size;
  if (vc_is_array(t)) return vc_array_len(t) * vc_size_of(vc_pointee(t));
  return 4;
}

int vc_is_ptr(Type t)
{
  return t >= TY_FIRST && g_unit->types[t].cls == TC_PTR;
}

int vc_is_struct(Type t)
{
  return t >= TY_FIRST && g_unit->types[t].cls == TC_STRUCT;
}

Type vc_pointee(Type t)
{
  return g_unit->types[t].to;
}

const Struct* vc_struct_of(Type t)
{
  return vc_is_struct(t) ? &g_unit->st[g_unit->types[t].st] : NULL;
}

// Un puntatore, o NULL.
static int pointerish(Type t)
{
  return vc_is_ptr(t) || t == TY_NULL;
}

// `from` arriva a `to` scendendo per primi campi: PCB -> HEAD -> LINK. Il
// primo campo sta a offset 0, quindi il puntatore resta lo stesso (C11
// 6.7.2.1, comma 15).
static int first_field_reaches(Type from, Type to)
{
  const Struct* s;
  while ((s = vc_struct_of(from)) != NULL && s->complete && s->nfields > 0)
  {
    from = s->field[0].type;
    if (from == to) return 1;
  }
  return 0;
}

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
    case TY_VOID:   return "void";
    case TY_NULL:   return "NULL";
    default:        break;
  }
  if (vc_is_struct(t)) return vc_struct_of(t)->name;
  static char buf[8][VC_NAME + 24];
  static int  next;
  char* b = buf[next++ % 8];
  if (vc_is_array(t))
  {
    snprintf(b, sizeof buf[0], "%s[%d]", vc_type_name(vc_pointee(t)), vc_array_len(t));
    return b;
  }
  // un puntatore: cio' a cui punta, poi gli asterischi attaccati (LINK*, TCB**)
  int stars = 0;
  while (vc_is_ptr(t) && stars < 8)
  {
    ++stars;
    t = vc_pointee(t);
  }
  snprintf(b, sizeof buf[0], "%s%.*s", vc_type_name(t), stars, "********");
  return b;
}

// Lo zero di un tipo, come si scrive: 0u, 0, o NULL.
static const char* zero_of(Type t)
{
  return vc_is_ptr(t) ? "NULL" : t == TY_SINT32 ? "0" : "0u";
}

// Il nome da mettere nell'esempio di un messaggio: la variabile, se e' una.
static const char* example(const Func* f, const Expr* e)
{
  if (e->kind == EX_VAR)    return f->vars[e->var].name;
  if (e->kind == EX_GLOBAL) return g_unit->glob[e->var].name;
  return "x";
}

// Il bersaglio di un assegnamento, per i messaggi: x, il campo, *p.
static const char* target_name(const Func* f, const Expr* e)
{
  static char buf[VC_NAME + 1];
  switch (e->kind)
  {
    case EX_VAR:
    case EX_GLOBAL:
      return example(f, e);
    case EX_MEMBER:
      return e->name;
    default:
      snprintf(buf, sizeof buf, "*%s", example(f, e->l));
      return buf;
  }
}

// e usato come valore. Il valore intero di una struttura non si usa
// (§3.131): si usa per puntatore, o un suo campo. Un array vale &a[0], come
// in C (§3.133): la globale resta tale, e il suo tipo diventa il puntatore.
static int as_value(Expr* e)
{
  if (vc_is_array(e->type))
  {
    e->decay = 1;
    e->type  = vc_ptr_to(vc_pointee(e->type), e->line);
    return e->type < 0 ? -1 : 0;
  }
  if (!vc_is_struct(e->type)) return 0;
  return vc_fail(e->line, "'%s' e' una struttura: si usa per puntatore, o un suo campo",
                 vc_type_name(e->type));
}

// Cio' che sta a sinistra di '=', '++' o '--': una variabile, una globale,
// un campo, *p, a[i].
static int is_lvalue(const Expr* e)
{
  return e->kind == EX_VAR || e->kind == EX_GLOBAL || e->kind == EX_MEMBER ||
         e->kind == EX_DEREF || e->kind == EX_INDEX;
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
    case EX_GLOBAL:
      e->type = g_unit->glob[e->var].type;
      return 0;
    case EX_CONST:
      return 0;                             // il tipo l'ha dato il parser
    case EX_NULL:
      e->type = TY_NULL;
      return 0;
    case EX_MEMBER:
    {
      if (check_expr(f, e->l, 0)) return -1;
      Type s = e->l->type;
      if (e->arrow)
      {
        if (!vc_is_ptr(s) || !vc_is_struct(vc_pointee(s)))
          return vc_fail(e->line, "'->' su un %s: ci vuole un puntatore a una struttura",
                         vc_type_name(s));
        s = vc_pointee(s);
      }
      else if (!vc_is_struct(s))
        return vc_fail(e->line, "'.' su un %s: ci vuole una struttura", vc_type_name(s));
      const Struct* st = vc_struct_of(s);
      if (!st->complete)
        return vc_fail(e->line, "'%s' non e' definita in questo file: i suoi campi non si vedono",
                       st->name);
      for (int i = 0; i < st->nfields; ++i)
        if (strcmp(st->field[i].name, e->name) == 0)
        {
          e->type = st->field[i].type;
          e->off  = st->field[i].off;
          return 0;
        }
      return vc_fail(e->line, "'%s' non ha il campo '%s'", st->name, e->name);
    }
    case EX_DEREF:
      if (check_expr(f, e->l, 0)) return -1;
      if (!vc_is_ptr(e->l->type))
        return vc_fail(e->line, "'*' su un %s: ci vuole un puntatore", vc_type_name(e->l->type));
      e->type = vc_pointee(e->l->type);
      return 0;
    case EX_ADDR:
      if (e->l->kind == EX_VAR && f->vars[e->l->var].type == TY_BOOL)
        return vc_fail(e->line, "'&%s': un boolean in memoria non ancora in vc",
                       f->vars[e->l->var].name);
      if (e->l->kind != EX_VAR && e->l->kind != EX_GLOBAL && e->l->kind != EX_MEMBER &&
          e->l->kind != EX_DEREF && e->l->kind != EX_INDEX)
        return vc_fail(e->line, "'&' vuole una variabile, una globale, un campo o un elemento");
      if (check_expr(f, e->l, 0)) return -1;
      if (vc_is_array(e->l->type))
      {
        const char* n = example(f, e->l);
        return vc_fail(e->line, "'&%s' su un array: si scrive &%s[0], o %s", n, n, n);
      }
      e->type = vc_ptr_to(e->l->type, e->line);
      return e->type < 0 ? -1 : 0;
    case EX_INDEX:
    {
      if (check_expr(f, e->l, 0)) return -1;
      Type a = e->l->type;
      if (vc_is_ptr(a))
        return vc_fail(e->line, "'[]' su un puntatore: l'indice si usa su un array (4.3c)");
      if (!vc_is_array(a))
        return vc_fail(e->line, "'[]' su un %s: ci vuole un array", vc_type_name(a));
      if (check_expr(f, e->r, 0) || as_value(e->r)) return -1;
      Type i = e->r->type;
      if (i != TY_UINT32 && i != TY_SINT32)
        return vc_fail(e->line, "l'indice di '%s' e' %s: un indice e' uint32 o sint32",
                       example(f, e->l), vc_type_name(i));
      const Expr* k = e->r->kind == EX_NEG ? e->r->l : e->r;
      if (k->kind == EX_CONST && (k != e->r || k->value >= (uint64_t)vc_array_len(a)))
        return vc_fail(e->line, "'%s[%s%llu]': fuori dall'array, che ha %d elementi",
                       example(f, e->l), k != e->r ? "-" : "", (unsigned long long)k->value,
                       vc_array_len(a));
      e->type = vc_pointee(a);
      return 0;
    }
    case EX_CALL:
      if (!top)
        return vc_fail(e->line, "'%s(...)' dentro un'espressione: una chiamata sta da sola, "
                       "come istruzione, valore o condizione", g_unit->func[e->callee].name);
      if (check_call(f, e)) return -1;
      if (e->type == TY_VOID)
        return vc_fail(e->line, "'%s' e' void: non ha un valore", g_unit->func[e->callee].name);
      return 0;
    case EX_NOT:
      if (check_expr(f, e->l, 0) || as_value(e->l)) return -1;
      if (e->l->type != TY_BOOL)
        return vc_fail(e->line, "'!' vuole un boolean: si confronta, per esempio %s == %s",
                       example(f, e->l), zero_of(e->l->type));
      e->type = TY_BOOL;
      return 0;
    case EX_NEG:
      if (check_expr(f, e->l, 0) || as_value(e->l)) return -1;
      if (pointerish(e->l->type))
        return vc_fail(e->line, "'-' su un puntatore: non e' VC");
      if (e->l->type == TY_BOOL)
        return vc_fail(e->line, "'-' su un boolean: non e' VC");
      if (e->l->type == TY_UINT32)
        return vc_fail(e->line, "'-' su un uint32: non e' VC (MISRA 10.1)");
      e->type = TY_SINT32;
      return 0;
    case EX_CAST:                           // e->type e' la destinazione
    {
      if (check_expr(f, e->l, 0) || as_value(e->l)) return -1;
      Type from = e->l->type, to = e->type;
      if (from == TY_BOOL)
        return vc_fail(e->line, "'(%s)' su un boolean: un boolean non diventa un numero",
                       vc_type_name(to));
      if (to == TY_BOOL)
        return vc_fail(e->line, "'(boolean)': si converte solo fra uint32 e sint32");
      if (vc_is_struct(to))
        return vc_fail(e->line, "'(%s)': una struttura si usa per puntatore", vc_type_name(to));
      if (vc_is_ptr(from) && !vc_is_ptr(to))
        return vc_fail(e->line, "'(%s)' su un %s: un puntatore non diventa un numero (MISRA 11.4)",
                       vc_type_name(to), vc_type_name(from));
      if (vc_is_ptr(to) && !pointerish(from))
        return vc_fail(e->line, "'(%s)' su un %s: un numero non diventa un puntatore (MISRA 11.4)",
                       vc_type_name(to), vc_type_name(from));
      if (vc_is_ptr(to) && from != TY_NULL && from != to &&
          !first_field_reaches(vc_pointee(from), vc_pointee(to)) &&
          !first_field_reaches(vc_pointee(to), vc_pointee(from)))
        return vc_fail(e->line, "'(%s)' da un %s: fra puntatori si converte solo una struttura "
                       "nel suo primo campo, e indietro (MISRA 11.3)",
                       vc_type_name(to), vc_type_name(from));
      return 0;
    }
    default:
      break;
  }
  if (check_expr(f, e->l, 0) || check_expr(f, e->r, 0)) return -1;
  if (as_value(e->l) || as_value(e->r)) return -1;
  Type a = e->l->type, b = e->r->type;
  if (pointerish(a) || pointerish(b))
  {
    switch (e->kind)
    {
      case EX_ADD: case EX_SUB:
        return vc_fail(e->line, "'%s' su un puntatore: l'aritmetica dei puntatori non e' VC "
                       "(MISRA 18.4)", op_name(e->kind));
      case EX_EQ: case EX_NE:
      case EX_LT: case EX_LE: case EX_GT: case EX_GE:
        if (!pointerish(a) || !pointerish(b) || (a != b && a != TY_NULL && b != TY_NULL) ||
            (a == b && a == TY_NULL))
          return vc_fail(e->line, "'%s' fra un %s e un %s: un puntatore si confronta con uno "
                         "dello stesso tipo, o con NULL (MISRA 11.9)", op_name(e->kind),
                         vc_type_name(a), vc_type_name(b));
        if (e->kind != EX_EQ && e->kind != EX_NE && (a == TY_NULL || b == TY_NULL))
          return vc_fail(e->line, "'%s' con NULL: NULL si confronta solo con == e !=",
                         op_name(e->kind));
        e->type = TY_BOOL;
        return 0;
      default:
        break;                              // && e ||: sotto, vogliono boolean
    }
  }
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
  if (check_expr(f, e, top) || as_value(e)) return -1;
  if (e->type == want) return 0;
  if (vc_is_ptr(want) && e->type == TY_NULL) return 0;
  if (pointerish(want) || pointerish(e->type))
    return vc_fail(line, "'%s' %s %s e il valore e' %s%s", who, verb, vc_type_name(want),
                   vc_type_name(e->type), vc_is_ptr(want) && e->kind == EX_CONST ?
                   ": un puntatore nullo si scrive NULL (MISRA 11.9)" : "");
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
  if (check_expr(f, e, 1) || as_value(e)) return -1;
  if (e->type != TY_BOOL)
    return vc_fail(line, "la condizione di '%s' non e' boolean: si confronta, per esempio %s != %s",
                   what, example(f, e), zero_of(e->type));
  return 0;
}

// La copia intera (§3.146): e e' una struttura del tipo want, la sorgente
// di una copy. Una struttura in VC e' sempre qualcosa che sta in memoria: una
// locale, una globale, *p, a[i].
static int check_copy(const Func* f, Expr* e, Type want, const char* who, int line)
{
  if (check_expr(f, e, 0)) return -1;
  if (e->type == want) return 0;
  return vc_fail(line, "'%s' e' %s e il valore e' %s", who, vc_type_name(want),
                 vc_type_name(e->type));
}

static int check_stmts(const Func* f, Stmt* s)
{
  for (; s != NULL; s = s->next)
  {
    switch (s->kind)
    {
      case ST_DECL:
      {
        const Var* v = &f->vars[s->var];
        if (s->zero)                        // = { 0 } (§3.148)
        {
          if (!vc_is_struct(v->type))
            return vc_fail(s->line, "'%s': { 0 } e' solo per una struttura", v->name);
          break;
        }
        if (vc_is_struct(v->type))
        {
          if (check_copy(f, s->e, v->type, v->name, s->line)) return -1;
          break;
        }
        if (check_value(f, s->e, v->type, v->name, "e'", s->line, 1)) return -1;
        break;
      }
      case ST_ASSIGN:
      {
        Expr* l = s->lhs;
        if (!is_lvalue(l))
          return vc_fail(s->line, "a sinistra di '=' ci vuole una variabile, un campo, *p "
                         "o a[i]");
        if (check_expr(f, l, 0)) return -1;
        if (vc_is_array(l->type))
          return vc_fail(s->line, "'%s' e' un array: un array non si assegna (nemmeno in C)",
                         target_name(f, l));
        if (vc_is_struct(l->type))
        {
          if (check_copy(f, s->e, l->type, target_name(f, l), s->line)) return -1;
          break;
        }
        if (check_value(f, s->e, l->type, target_name(f, l), "e'", s->line, 1)) return -1;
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
      case ST_USE:                          // (void)p: il parser l'ha gia' visto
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
      case ST_INCR:
      {
        const char* op = s->delta > 0 ? "++" : "--";
        if (!is_lvalue(s->lhs))
          return vc_fail(s->line, "'%s' vuole una variabile, un campo, *p o a[i]", op);
        if (check_expr(f, s->lhs, 0)) return -1;
        Type t = s->lhs->type;
        if (vc_is_ptr(t))
          return vc_fail(s->line, "'%s' su un puntatore: non ancora in vc (rimandato, 4.3c)", op);
        if (t != TY_UINT32 && t != TY_SINT32)
          return vc_fail(s->line, "'%s' su un %s: ci vuole un intero", op, vc_type_name(t));
        break;
      }
      case ST_FOR:
        if (check_stmts(f, s->init)) return -1;
        if (check_cond(f, s->e, "for", s->line)) return -1;
        if (check_stmts(f, s->step) || check_stmts(f, s->body)) return -1;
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
    if (visit_expr(s->e) || visit_stmts(s->body) || visit_stmts(s->els) ||
        visit_stmts(s->init) || visit_stmts(s->step))
      return -1;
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

// MISRA 2.7 (§3.148): ogni parametro compare nel corpo, letto, scritto, con
// &, o in (void)p; se lo e' apposta.
static void used_expr(const Expr* e, int* used)
{
  if (!e) return;
  if (e->kind == EX_VAR) used[e->var] = 1;
  used_expr(e->l, used);
  used_expr(e->r, used);
  for (int i = 0; i < e->nargs; ++i) used_expr(e->args[i], used);
}

static void used_stmts(const Stmt* s, int* used)
{
  for (; s != NULL; s = s->next)
  {
    if (s->kind == ST_USE) used[s->var] = 1;
    used_expr(s->e, used);
    used_expr(s->lhs, used);
    used_stmts(s->init, used);
    used_stmts(s->step, used);
    used_stmts(s->body, used);
    used_stmts(s->els, used);
  }
}

static int check_params_used(const Func* f)
{
  int used[VC_MAX_VARS] = { 0 };
  used_stmts(f->body, used);
  for (int i = 0; i < f->nparams; ++i)
    if (!used[i])
      return vc_fail(f->vars[i].line, "'%s': un parametro inutilizzato (MISRA 2.7): se lo "
                     "e' apposta, si scrive (void)%s;", f->vars[i].name, f->vars[i].name);
  return 0;
}

int vc_types(Unit* u)
{
  g_unit = u;
  for (int i = 0; i < u->nfunc; ++i)
  {
    Func* f = &u->func[i];
    if (!f->has_body) continue;
    if (check_stmts(f, f->body) || check_params_used(f)) return -1;
    if (f->ret != TY_VOID && !ends_with_return(f->body))
      return vc_fail(f->end_line, "'%s' puo' arrivare in fondo senza return", f->name);
  }
  memset(g_state, 0, sizeof g_state);
  g_depth = 0;
  for (int i = 0; i < u->nfunc; ++i)
    if (u->func[i].has_body && g_state[i] == 0 && visit_func(i)) return -1;
  return 0;
}
