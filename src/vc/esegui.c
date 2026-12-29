// ---------------------------------------------------------------------------
//  esegui.c — l'interprete dell'IR: vc --esegui-ir (29/12/2026, §3.139).
//
//      vc x.c --esegui-ir x.casi [--traccia out/x.traccia]
//
//  Esegue l'IR di x.c sui casi di x.casi, senza backend e senza vcpu_sim, e
//  scrive un numero per caso, come il main in C dell'oracolo: e' la terza
//  colonna (docs/proposta-vc.md, sezione 8). Se gcc e vcpu_sim danno un
//  numero e l'IR un altro, l'errore e' nella semantica scritta qui.
//
//  I NUMERI SONO INTERI ESATTI, in un __int128: un s32 -1 vale -1, un u64 sta
//  intero. add, sub e mul danno il numero vero, wrap lo riporta modulo 2^32,
//  e un confronto confronta due numeri: l'interprete non ha bisogno del
//  segno, che nella macchina serve a leggere i bit. Dopo ogni istruzione il
//  valore deve stare nel suo tipo (un u33 in [0, 2^33)): un wrap mancante si
//  ferma li', non diventa un numero sbagliato piu' avanti.
//
//  LA MEMORIA E' SUA, fatta di OGGETTI: ogni globale ha la sua misura e un
//  indirizzo suo, da 0x1000 in su, con un buco fra un oggetto e l'altro. Una
//  load o una store legge o scrive 4 byte (la riga "memoria:" dell'IR) dentro
//  un oggetto solo. Le globali partono a zero e passano da un caso al
//  successivo, come sugli altri due lati dell'oracolo.
//
//  SI FERMA, con un messaggio che nomina la riga di VC e il caso:
//      su un accesso fuori da ogni oggetto (anche NULL): in C e' un
//      comportamento indefinito, e qui si vede;
//      su una chiamata a una funzione senza corpo, o su una globale extern:
//      sono in assembly, e l'interprete non le ha;
//      dopo TETTO_PASSI istruzioni in un caso: un ciclo che non finisce.
//
//  LA TRACCIA, solo con --traccia: un'istruzione per riga, com'e' scritta in
//  --emit-ir, coi valori letti e scritti. Al piu' TETTO_TRACCIA righe, poi
//  "traccia troncata". Il file va su disco, in out/: lo scratchpad e' RAM.
//
//  I CASI: il formato di tests/vc/aritmetica.casi, letto qui (non col lessico
//  di vc, che nominerebbe il .c negli errori). Le regole sulle costanti sono
//  quelle di tools/oracolo.py: un uint32 col suffisso u, un sint32 senza,
//  un boolean TRUE o FALSE.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <stdarg.h>
#include <string.h>

typedef __int128 Num;

#define TETTO_PASSI   10000000L
#define TETTO_TRACCIA 100000L
#define MEM_BYTES     (16 * 1024 * 1024)
#define MEM_BASE      0x1000
#define MEM_GAP       16
#define STACK_NUMS    65536
#define CASI_BYTES    (256 * 1024)

static const IrUnit* g_ir;
static uint8_t       g_mem[MEM_BYTES];
static uint32_t      g_base[VC_MAX_GLOBAL];   // l'indirizzo di ogni globale
static int           g_label_pos[VC_MAX_IR + 1];
static Num           g_stack[STACK_NUMS];
static int           g_sp;
static long          g_steps;
static FILE*         g_trace;
static long          g_trace_lines;
static char          g_casi[CASI_BYTES + 1];
static const char*   g_case;                  // "x.casi:5: paga(1)", per i messaggi

// Un numero esatto in decimale.
static const char* num_text(Num v, char* buf, int n)
{
  char tmp[48];
  int  k = 0, neg = v < 0;
  unsigned __int128 u = neg ? -(unsigned __int128)v : (unsigned __int128)v;
  do { tmp[k++] = (char)('0' + (int)(u % 10)); u /= 10; } while (u && k < 46);
  int i = 0;
  if (neg && i < n - 1) buf[i++] = '-';
  while (k && i < n - 1) buf[i++] = tmp[--k];
  buf[i] = '\0';
  return buf;
}

static int stop(const IrOp* o, const char* fmt, ...)
{
  char msg[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  return vc_fail(o->line, "esegui-ir: %s (il caso %s)", msg, g_case);
}

// L'oggetto che contiene i 4 byte da addr, o -1.
static int object_at(Num addr)
{
  for (int i = 0; i < g_ir->nglob; ++i)
    if (addr >= g_base[i] && addr + 4 <= (Num)g_base[i] + g_ir->gsize[i]) return i;
  return -1;
}

static Num value(const Num* vars, const Num* temps, Val v)
{
  if (v.kind == VA_TEMP) return temps[v.n];
  if (v.kind == VA_VAR)  return vars[v.n];
  return (Num)v.value;
}

static int compare(Cmp c, Num a, Num b)
{
  switch (c)
  {
    case CMP_EQ: return a == b;
    case CMP_NE: return a != b;
    case CMP_LT: return a < b;
    case CMP_LE: return a <= b;
    case CMP_GT: return a > b;
    default:     return a >= b;
  }
}

// Una riga della traccia: l'istruzione, i valori letti, quello scritto.
static void trace(const IrFunc* f, const IrOp* o, const Num* vars, const Num* temps,
                  int has_d, Num d)
{
  if (!g_trace) return;
  if (g_trace_lines == TETTO_TRACCIA)
  {
    fprintf(g_trace, "traccia troncata dopo %ld righe\n", TETTO_TRACCIA);
    ++g_trace_lines;
  }
  if (g_trace_lines > TETTO_TRACCIA) return;
  ++g_trace_lines;
  char text[256], b[48];
  vc_ir_op_text(g_ir, f, o, text, sizeof text);
  fprintf(g_trace, "%s: %-28s", f->name, text);
  Val r[2 + VC_MAX_PARAM];
  int n = 0;
  r[n++] = o->a;
  r[n++] = o->b;
  for (int i = 0; i < o->nargs; ++i) r[n++] = o->args[i];
  for (int i = 0; i < n; ++i)
  {
    if (r[i].kind == VA_TEMP)
      fprintf(g_trace, " t%d=%s", r[i].n, num_text(value(vars, temps, r[i]), b, sizeof b));
    else if (r[i].kind == VA_VAR)
      fprintf(g_trace, " %s=%s", f->vars[r[i].n].name,
              num_text(value(vars, temps, r[i]), b, sizeof b));
  }
  if (has_d) fprintf(g_trace, " -> %s", num_text(d, b, sizeof b));
  fprintf(g_trace, "\n");
}

static int run(const IrFunc* f, const Num* args, Num* ret)
{
  const IrOp* ops = &g_ir->op[f->first];
  int need = f->nvars + f->ntemps + 1;
  if (g_sp + need > STACK_NUMS)
    return vc_fail(f->nops ? ops[0].line : 0, "esegui-ir: la pila dell'interprete e' piena "
                   "(il caso %s)", g_case);
  Num* vars  = &g_stack[g_sp];
  Num* temps = vars + f->nvars;
  g_sp += need;
  memset(vars, 0, sizeof(Num) * (size_t)need);
  for (int i = 0; i < f->nparams; ++i) vars[i] = args[i];

  int pc = 0;
  for (;;)
  {
    const IrOp* o = &ops[pc++];
    if (o->op == IR_LABEL) continue;
    if (++g_steps > TETTO_PASSI)
      return stop(o, "piu' di %ld istruzioni: un ciclo che non finisce?", TETTO_PASSI);
    Num a = value(vars, temps, o->a), b = value(vars, temps, o->b), r = 0;
    int has_d = o->d.kind != VA_CONST;
    switch (o->op)
    {
      case IR_ADD: r = a + b; break;
      case IR_SUB: r = a - b; break;
      case IR_MUL: r = a * b; break;
      case IR_WRAP:
      {
        Num m = (Num)1 << 32;
        r = ((a % m) + m) % m;
        if (o->ty.kind == IK_S && r >= m / 2) r -= m;
        break;
      }
      case IR_SET: r = compare(o->cmp, a, b); break;
      case IR_MOV: r = a; break;
      case IR_JMP:
        pc = g_label_pos[o->label];
        break;
      case IR_BR:
        if (compare(o->cmp, a, b)) pc = g_label_pos[o->label];
        break;
      case IR_CALL:
      {
        int fi = g_ir->ffunc[o->callee];
        if (fi < 0)
          return stop(o, "chiamata a '%s': il corpo e' in assembly, e l'interprete non "
                      "lo ha", g_ir->fname[o->callee]);
        Num in[VC_MAX_PARAM];
        for (int i = 0; i < o->nargs; ++i) in[i] = value(vars, temps, o->args[i]);
        trace(f, o, vars, temps, 0, 0);
        if (run(&g_ir->func[fi], in, &r)) return -1;
        break;
      }
      case IR_RET:
      case IR_RET_VOID:
        trace(f, o, vars, temps, 0, 0);
        if (o->op == IR_RET) *ret = a;
        g_sp -= need;
        return 0;
      case IR_ADDR:
        r = g_base[o->sym];
        break;
      case IR_LOAD:
      case IR_STORE:
      {
        char t[48];
        Num addr = a + o->off;
        int obj = object_at(addr);
        if (obj < 0)
          return stop(o, "accesso a %s: fuori da ogni oggetto", num_text(addr, t, sizeof t));
        if (!g_ir->gdefined[obj])
          return stop(o, "'%s' e' in assembly: l'interprete non ne ha il contenuto",
                      g_ir->gname[obj]);
        uint8_t* p = &g_mem[(uint32_t)addr - MEM_BASE];
        if (o->op == IR_STORE)
        {
          uint32_t w = (uint32_t)(uint64_t)b;   // s32: i bit di b modulo 2^32
          for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(w >> (8 * i));
          break;
        }
        uint32_t w = 0;
        for (int i = 0; i < 4; ++i) w |= (uint32_t)p[i] << (8 * i);
        r = o->ty.kind == IK_S ? (Num)(int32_t)w : (Num)w;
        break;
      }
      case IR_LABEL:
        break;
    }
    if (has_d)
    {
      char t[48];
      if (o->ty.kind != IK_NONE && !vc_ir_fits(o->ty, r))
        return stop(o, "il valore %s non sta in %s", num_text(r, t, sizeof t),
                    vc_ir_type_name(o->ty));
      if (o->d.kind == VA_TEMP) temps[o->d.n] = r;
      else                      vars[o->d.n]  = r;
    }
    if (o->op != IR_CALL) trace(f, o, vars, temps, has_d, r);
  }
}

// --- i casi -----------------------------------------------------------------

static int casi_fail(const char* path, int line, const char* fmt, ...)
{
  char msg[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  fprintf(stderr, "%s:%d: %s\n", path, line, msg);
  return -1;
}

static int is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static int is_word(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Un argomento del tipo t: le regole di tools/oracolo.py.
static int argument(const char* s, IrType t, Num* out, const char* path, int line)
{
  if (t.kind == IK_BOOL)
  {
    if (strcmp(s, "TRUE") == 0)  { *out = 1; return 0; }
    if (strcmp(s, "FALSE") == 0) { *out = 0; return 0; }
    return casi_fail(path, line, "'%s' per un boolean: si scrive TRUE o FALSE", s);
  }
  const char* p = s;
  int neg = 0, u = 0, base = 10;
  if (*p == '-') { neg = 1; ++p; while (is_space(*p)) ++p; }
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
  else if (p[0] == '0' && p[1] >= '0' && p[1] <= '9')
    return casi_fail(path, line, "'%s': le costanti ottali non sono VC", s);
  Num v = 0;
  int digits = 0;
  for (;; ++p, ++digits)
  {
    int d = (*p >= '0' && *p <= '9') ? *p - '0'
          : base == 16 && *p >= 'a' && *p <= 'f' ? *p - 'a' + 10
          : base == 16 && *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
    if (d < 0) break;
    v = v * base + d;
    if (v > ((Num)1 << 40)) return casi_fail(path, line, "'%s' non sta in 32 bit", s);
  }
  if (*p == 'u' || *p == 'U') { u = 1; ++p; }
  if (!digits || *p) return casi_fail(path, line, "'%s' non e' una costante", s);
  if (t.kind == IK_U)
  {
    if (!u || neg)
      return casi_fail(path, line, "'%s' per un uint32: si scrive col suffisso u, senza meno", s);
  }
  else if (u)
    return casi_fail(path, line, "'%s' per un sint32: si scrive senza u", s);
  *out = neg ? -v : v;
  if (!vc_ir_fits(t, *out)) return casi_fail(path, line, "'%s' non sta in %s", s,
                                             vc_ir_type_name(t));
  return 0;
}

static int case_type_ok(IrType t)
{
  return t.kind == IK_BOOL || ((t.kind == IK_U || t.kind == IK_S) && t.bits == 32);
}

// Una riga dei casi: nome(argomenti). Esegue la chiamata e ne scrive il
// risultato.
static int one_case(char* text, const char* path, int line)
{
  char where[VC_NAME + 300];
  snprintf(where, sizeof where, "%s:%d: %s", path, line, text);
  g_case = where;

  char* p = text;
  char* name = p;
  while (is_word(*p)) ++p;
  char* name_end = p;
  while (is_space(*p)) ++p;
  if (name_end == name || *p != '(')
    return casi_fail(path, line, "atteso nome(argomenti), trovato '%s'", text);
  *name_end = '\0';
  ++p;
  char* close = strrchr(p, ')');
  if (!close) return casi_fail(path, line, "manca la ')'");
  for (char* q = close + 1; *q; ++q)
    if (!is_space(*q)) return casi_fail(path, line, "qualcosa dopo la ')'");
  *close = '\0';

  int c = -1;
  for (int i = 0; i < g_ir->nfname; ++i)
    if (strcmp(g_ir->fname[i], name) == 0) c = i;
  if (c < 0) return casi_fail(path, line, "'%s' non e' una funzione del sorgente", name);
  int ok = case_type_ok(g_ir->fret[c]);
  for (int i = 0; i < g_ir->fnpar[c]; ++i) ok = ok && case_type_ok(g_ir->fpar[c][i]);
  if (!ok)
    return casi_fail(path, line, "'%s': i casi chiamano solo funzioni di uint32, sint32 e "
                     "boolean", name);

  Num args[VC_MAX_PARAM];
  int n = 0;
  char* a = p;
  while (is_space(*a)) ++a;
  if (*a)
    for (;;)
    {
      char* comma = strchr(a, ',');
      if (comma) *comma = '\0';
      char* e = a + strlen(a);
      while (e > a && is_space(e[-1])) *--e = '\0';
      while (is_space(*a)) ++a;
      if (n >= g_ir->fnpar[c]) { n = VC_MAX_PARAM + 1; break; }
      if (argument(a, g_ir->fpar[c][n], &args[n], path, line)) return -1;
      ++n;
      if (!comma) break;
      a = comma + 1;
    }
  if (n != g_ir->fnpar[c])
    return casi_fail(path, line, "'%s' vuole %d argomenti", name, g_ir->fnpar[c]);
  if (g_ir->ffunc[c] < 0)
    return casi_fail(path, line, "'%s' e' in assembly: l'interprete non la ha", name);

  if (g_trace && g_trace_lines < TETTO_TRACCIA)
    fprintf(g_trace, "# %s\n", where);
  Num r = 0;
  char b[48];
  g_steps = 0;
  g_sp = 0;
  if (run(&g_ir->func[g_ir->ffunc[c]], args, &r)) return -1;
  printf("%s\n", num_text(r, b, sizeof b));
  return 0;
}

int vc_esegui(const IrUnit* ir, const char* casi, const char* traccia)
{
  g_ir = ir;
  // la memoria: un oggetto per globale, con un buco fra l'uno e l'altro
  uint32_t next = MEM_BASE;
  for (int i = 0; i < ir->nglob; ++i)
  {
    next = (next + 15u) & ~15u;
    g_base[i] = next;
    if ((uint64_t)next + (uint64_t)ir->gsize[i] + MEM_GAP > (uint64_t)MEM_BASE + MEM_BYTES)
    {
      fprintf(stderr, "vc --esegui-ir: le globali superano la memoria dell'interprete "
              "(%d byte)\n", MEM_BYTES);
      return -1;
    }
    next += (uint32_t)ir->gsize[i] + MEM_GAP;
  }
  for (int k = 0; k < ir->nops; ++k)
    if (ir->op[k].op == IR_LABEL)
    {
      // la riga dentro la sua funzione
      for (int i = 0; i < ir->nfunc; ++i)
        if (k >= ir->func[i].first && k < ir->func[i].first + ir->func[i].nops)
          g_label_pos[ir->op[k].label] = k - ir->func[i].first;
    }

  FILE* in = fopen(casi, "r");
  if (!in) { fprintf(stderr, "vc --esegui-ir: non riesco a leggere %s\n", casi); return -1; }
  size_t n = fread(g_casi, 1, CASI_BYTES + 1, in);
  fclose(in);
  if (n > CASI_BYTES)
  {
    fprintf(stderr, "vc --esegui-ir: %s supera %d byte\n", casi, CASI_BYTES);
    return -1;
  }
  g_casi[n] = '\0';

  if (traccia)
  {
    g_trace = fopen(traccia, "w");
    if (!g_trace) { fprintf(stderr, "vc --esegui-ir: non riesco a scrivere %s\n", traccia); return -1; }
  }
  int rc = 0, line = 0, any = 0;
  for (char* s = g_casi; *s && !rc; )
  {
    char* e = strchr(s, '\n');
    if (e) *e = '\0';
    ++line;
    char* hash = strchr(s, '#');
    if (hash) *hash = '\0';
    while (is_space(*s)) ++s;
    char* t = s + strlen(s);
    while (t > s && is_space(t[-1])) *--t = '\0';
    if (*s)
    {
      any = 1;
      rc = one_case(s, casi, line);
    }
    if (!e) break;
    s = e + 1;
  }
  if (!rc && !any) rc = casi_fail(casi, line, "nessun caso");
  if (g_trace && fclose(g_trace))
  {
    fprintf(stderr, "vc --esegui-ir: errore scrivendo %s\n", traccia);
    rc = -1;
  }
  g_trace = NULL;
  return rc;
}
