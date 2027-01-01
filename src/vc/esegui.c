// ---------------------------------------------------------------------------
//  esegui.c — l'interprete dell'IR: vc --esegui-ir (29/12/2026, §3.139).
//
//      vc x.c --esegui-ir x.casi [--traccia out/x.traccia | --traccia -]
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
//      dopo TETTO_PASSI istruzioni in un caso: un ciclo che non finisce;
//      su un forall falso (qui sotto).
//
//  IL FORALL (§3.142) si esegue come il ciclo, i giri in avanti, ma col
//  CONTROLLO DEGLI ACCESSI (docs/proposta-vc.md, sezione 8): per ogni parola
//  toccata dentro un forall, quale giro l'ha scritta e quali giri l'hanno
//  letta. Se un giro legge cio' che un altro ha scritto, o scrive cio' che un
//  altro ha letto o scritto, il permesso di cambiare l'ordine e' falso, e si
//  ferma: "forall della riga 67: il giro k=1 legge testa+8, scritto dal giro
//  k=0". Il giro e' il valore dell'indice, col suo nome, come nella traccia
//  (§3.144): con j da -2, "il giro j=-1". Le variabili del giro (§3.143) non sono
//  memoria: ognuna e' di un giro solo, e il verificatore ha gia' controllato
//  che nessun giro legga quella del giro prima. Le chiamate contano come il
//  giro che le fa. Con i forall uno dentro l'altro il controllo e' per livello: i giri di
//  quello interno fra loro, dentro un giro di quello esterno, e i giri di
//  quello esterno fra loro. I livelli si contano anche attraverso le
//  chiamate, fino a LIVELLI_ESEGUI: il tetto del verificatore,
//  VC_FORALL_LIVELLI, e' per funzione (§3.144). E' il test LRPD (Rauchwerger e Padua, 1995, a
//  memoria) con una tabella fissa: al piu' OMBRA_TETTO parole per forall.
//
//  LE LOCALI IN MEMORIA (§3.145): ogni chiamata crea un oggetto per ogni
//  "local" della funzione, col suo nome (m+4 nei messaggi), e il ret lo fa
//  morire: un accesso dopo e' fuori da ogni oggetto. Gli indirizzi crescono
//  e dentro un caso non tornano indietro, cosi' un puntatore a una locale
//  morta non trova quella di una chiamata dopo. Per ogni byte di una locale
//  l'interprete sa se e' stato scritto: una load, o una copy, che legge un
//  byte MAI SCRITTO si ferma (le globali partono a zero, come in C). Una copy
//  fra due blocchi che si sovrappongono in parte si ferma, come in C. Una
//  locale nata dentro un giro e' di quel giro: il controllo degli accessi
//  non la guarda per i forall gia' aperti quando e' nata.
//
//  LA TRACCIA, solo con --traccia, e' per un essere umano (§3.141): per ogni
//  caso la chiamata, ogni istruzione eseguita com'e' scritta in --emit-ir coi
//  valori letti e scritti, i salti fatti o no, le etichette dove si arriva, le
//  chiamate rientrate col valore restituito, e "= risultato". Ogni numero in
//  decimale e, fra parentesi, coi bit nella larghezza del tipo. Al piu'
//  TETTO_TRACCIA righe, poi "traccia troncata". Su un file (in out/, mai
//  nello scratchpad: e' RAM), o con "--traccia -" sullo schermo, al posto
//  dei numeri per l'oracolo, che il risultato e' gia' nella traccia.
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
static int           g_forall_end[VC_MAX_IR]; // di un forall: la riga del suo endforall

// Una locale in memoria viva (§3.145): nasce con la chiamata, muore col ret.
typedef struct
{
  uint32_t    base;
  int         size;
  const char* name;
  int         depth;        // i forall aperti quando nasce: per loro e' del giro
} Locale;

#define MAX_LOCALI 4096     // vive insieme

static Locale        g_loc[MAX_LOCALI];
static int           g_nloc;
static uint32_t      g_loc_base;              // dove cominciano, dopo le globali
static uint32_t      g_loc_top;               // la prossima: cresce per tutto il caso
static uint8_t       g_scritto[MEM_BYTES];    // per ogni byte di una locale: scritto?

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

// Gli oggetti: le globali da 0 a nglob - 1, poi le locali vive.
static uint32_t obj_base(int obj)
{
  return obj < g_ir->nglob ? g_base[obj] : g_loc[obj - g_ir->nglob].base;
}

static int obj_size(int obj)
{
  return obj < g_ir->nglob ? g_ir->gsize[obj] : g_loc[obj - g_ir->nglob].size;
}

static const char* obj_name(int obj)
{
  return obj < g_ir->nglob ? g_ir->gname[obj] : g_loc[obj - g_ir->nglob].name;
}

// L'oggetto che contiene gli n byte da addr, o -1.
static int object_at(Num addr, int n)
{
  for (int i = 0; i < g_ir->nglob + g_nloc; ++i)
    if (addr >= obj_base(i) && addr + n <= (Num)obj_base(i) + obj_size(i)) return i;
  return -1;
}

// "m+4": l'indirizzo col nome del suo oggetto, o il numero.
static const char* where_text(Num addr, char* buf, int n)
{
  int obj = object_at(addr, 1);
  if (obj < 0) return num_text(addr, buf, n);
  uint32_t off = (uint32_t)addr - obj_base(obj);
  snprintf(buf, (size_t)n, off ? "%s+%u" : "%s", obj_name(obj), off);
  return buf;
}

// Gli n byte da addr, dentro l'oggetto obj, si leggono: una globale definita
// qui, o byte di una locale gia' scritti.
static int readable(const IrOp* o, int obj, Num addr, int n)
{
  char t[VC_NAME + 16];
  if (obj < g_ir->nglob)
  {
    if (g_ir->gdefined[obj]) return 0;
    return stop(o, "'%s' e' in assembly: l'interprete non ne ha il contenuto", g_ir->gname[obj]);
  }
  for (int i = 0; i < n; ++i)
    if (!g_scritto[(uint32_t)addr - MEM_BASE + (uint32_t)i])
      return stop(o, "legge %s, mai scritto", where_text(addr + i, t, sizeof t));
  return 0;
}

static int writable(const IrOp* o, int obj)
{
  if (obj >= g_ir->nglob || g_ir->gdefined[obj]) return 0;
  return stop(o, "'%s' e' in assembly: l'interprete non ne ha il contenuto", g_ir->gname[obj]);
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

// --- la traccia (§3.141) -----------------------------------------------------
//
// Per un essere umano: ogni istruzione eseguita col suo testo, i valori letti
// e quello scritto. Un numero e' in decimale e, fra parentesi, coi suoi bit
// in esadecimale nella larghezza del tipo, in complemento a due e a gruppi di
// quattro cifre: -2147483649 (0x1_7FFF_FFFF) e' un s33, e il 33esimo bit si
// vede. Una chiamata rientra di quattro colonne, e al ritorno "-> valore".

#define TRACE_COL 36        // la colonna dei valori

static int g_depth;         // le chiamate annidate dentro il caso

// I bit di v nella larghezza di t, in esadecimale: 0x1_7FFF_FFFF.
static const char* hex_text(Num v, IrType t, char* buf, int n)
{
  int w = t.kind == IK_U || t.kind == IK_S ? t.bits
        : t.kind == IK_PTR ? 8 * VC_PTR_SIZE : t.kind == IK_BOOL ? 1 : 64;
  unsigned __int128 u = (unsigned __int128)v & ((((unsigned __int128)1) << w) - 1);
  char tmp[40];
  int k = 0;
  do
  {
    if (k && k % 5 == 4) tmp[k++] = '_';
    tmp[k++] = "0123456789ABCDEF"[(int)(u & 15)];
    u >>= 4;
  } while (u && k < 38);
  int i = 0;
  if (n > 3) { buf[i++] = '0'; buf[i++] = 'x'; }
  while (k && i < n - 1) buf[i++] = tmp[--k];
  buf[i] = '\0';
  return buf;
}

// "5 (0x5)": il numero e i suoi bit.
static const char* both_text(Num v, IrType t, char* buf, int n)
{
  char d[48], h[48];
  snprintf(buf, (size_t)n, "%s (%s)", num_text(v, d, sizeof d), hex_text(v, t, h, sizeof h));
  return buf;
}

// Una riga, senza gli spazi in fondo; dopo TETTO_TRACCIA righe, una sola
// riga che lo dice.
static void trace_line(const char* s)
{
  if (!g_trace || g_trace_lines > TETTO_TRACCIA) return;
  if (g_trace_lines++ == TETTO_TRACCIA)
  {
    fprintf(g_trace, "traccia troncata dopo %ld righe\n", TETTO_TRACCIA);
    return;
  }
  int n = (int)strlen(s);
  while (n && s[n - 1] == ' ') --n;
  fprintf(g_trace, "%.*s\n", n, s);
}

// Il tipo del temporaneo t in f: quello dell'istruzione che lo scrive.
static IrType temp_type(const IrFunc* f, int t)
{
  IrType none = { IK_NONE, 0 };
  for (int k = 0; k < f->nops; ++k)
  {
    const IrOp* o = &g_ir->op[f->first + k];
    if (o->d.kind == VA_TEMP && o->d.n == t) return o->ty;
  }
  return none;
}

static IrType val_type(const IrFunc* f, Val v)
{
  IrType none = { IK_NONE, 0 };
  if (v.kind == VA_TEMP) return temp_type(f, v.n);
  if (v.kind == VA_VAR)  return f->vty[v.n];
  return none;
}

// Una riga della traccia: l'istruzione, i valori letti, quello scritto, e
// `tail` (un salto: "salta a L1", "non salta").
static void trace(const IrFunc* f, const IrOp* o, const Num* vars, const Num* temps,
                  int has_d, Num d, const char* tail)
{
  if (!g_trace || g_trace_lines > TETTO_TRACCIA) return;
  char line[512], text[256], b[96];
  vc_ir_op_text(g_ir, f, o, text, sizeof text);
  int n = snprintf(line, sizeof line, "%*s%s", 2 + 4 * g_depth, "", text);
  while (n < TRACE_COL - 1 && n < (int)sizeof line - 1) line[n++] = ' ';
  line[n] = '\0';
  Val r[2 + VC_MAX_PARAM];
  int k = 0;
  r[k++] = o->a;
  r[k++] = o->b;
  for (int i = 0; i < o->nargs; ++i) r[k++] = o->args[i];
  for (int i = 0; i < k && n < (int)sizeof line; ++i)
  {
    if (r[i].kind == VA_CONST) continue;
    const char* name = f->vars[r[i].n].name;
    char tn[16];
    if (r[i].kind == VA_TEMP) { snprintf(tn, sizeof tn, "t%d", r[i].n); name = tn; }
    n += snprintf(line + n, sizeof line - (size_t)n, " %s=%s", name,
                  both_text(value(vars, temps, r[i]), val_type(f, r[i]), b, sizeof b));
  }
  if (has_d && n < (int)sizeof line)
    n += snprintf(line + n, sizeof line - (size_t)n, " -> %s", both_text(d, o->ty, b, sizeof b));
  if (tail && n < (int)sizeof line) snprintf(line + n, sizeof line - (size_t)n, ": %s", tail);
  trace_line(line);
}

// --- il forall e il controllo degli accessi (§3.142) ------------------------

// I forall in corso, uno dentro l'altro anche attraverso le chiamate: un IR
// che passa il verificatore ne ha al piu' VC_FORALL_LIVELLI per funzione, e
// qui arriva a LIVELLI_ESEGUI con una catena di chiamate normale. La tabella
// ha un segno per livello, ma il bss costa solo le pagine toccate (§3.144).
#define LIVELLI_ESEGUI 16

// Un forall in corso, dal piu' esterno, anche attraverso le chiamate.
typedef struct
{
  int         var;          // l'indice
  const char* name;         // il suo nome, per il messaggio
  Num         cur, end;     // il giro, e il primo valore fuori
  int         body;         // la riga dopo il forall, dove ricomincia un giro
  uint32_t    inst;         // quale esecuzione del forall: i segni vecchi non contano
  int         line;
} Giro;

// Cio' che un livello sa di una parola: chi l'ha scritta, fino a due giri
// diversi che l'hanno letta (se due l'hanno letta, uno dei due non e' quello
// che scrive).
typedef struct
{
  uint32_t inst;
  int      has_w, nr;
  int64_t  w, r[2];
} Segno;

typedef struct
{
  uint32_t word;            // l'indirizzo diviso per 4
  int      used;
  Segno    liv[LIVELLI_ESEGUI];
} Ombra;

#define OMBRA_PAROLE 16384  // la tabella, una potenza di due
#define OMBRA_TETTO  8192   // le parole ricordate: piena a meta'

static Giro     g_giro[LIVELLI_ESEGUI];
static int      g_ngiri;
static uint32_t g_inst;
static Ombra    g_ombra[OMBRA_PAROLE];
static int      g_usate[OMBRA_TETTO];
static int      g_nusate;

static void ombra_clear(void)
{
  for (int i = 0; i < g_nusate; ++i) g_ombra[g_usate[i]].used = 0;
  g_nusate = 0;
}

// Il giro corrente di ogni livello tocca la parola word: va bene, o si ferma.
static int touch(const IrOp* o, int obj, uint32_t word, int write)
{
  // una locale nata dentro un giro e' di quel giro (§3.145): per i forall
  // aperti quando e' nata non si guarda, e non occupa la tabella
  int from = obj < g_ir->nglob ? 0 : g_loc[obj - g_ir->nglob].depth;
  if (from >= g_ngiri) return 0;
  uint32_t h = (word * 2654435761u) & (OMBRA_PAROLE - 1);
  while (g_ombra[h].used && g_ombra[h].word != word) h = (h + 1) & (OMBRA_PAROLE - 1);
  Ombra* e = &g_ombra[h];
  if (!e->used)
  {
    if (g_nusate == OMBRA_TETTO)
      return stop(o, "forall della riga %d: il controllo degli accessi ricorda %d parole, e "
                  "i giri ne toccano di piu'", g_giro[0].line, OMBRA_TETTO);
    memset(e, 0, sizeof *e);
    e->used = 1;
    e->word = word;
    g_usate[g_nusate++] = (int)h;
  }
  for (int l = from; l < g_ngiri; ++l)
  {
    const Giro* g = &g_giro[l];
    Segno* sg = &e->liv[l];
    if (sg->inst != g->inst) { memset(sg, 0, sizeof *sg); sg->inst = g->inst; }
    int64_t k = (int64_t)g->cur, other = 0;
    const char* how = NULL;
    if (sg->has_w && sg->w != k) { how = "scritto"; other = sg->w; }
    for (int i = 0; write && !how && i < sg->nr; ++i)
      if (sg->r[i] != k) { how = "letto"; other = sg->r[i]; }
    if (how)
    {
      char a[48], b[48], where[VC_NAME + 16];
      uint32_t off = word * 4 - obj_base(obj);
      snprintf(where, sizeof where, off ? "%s+%u" : "%s", obj_name(obj), off);
      return stop(o, "forall della riga %d: il giro %s=%s %s %s, %s dal giro %s=%s",
                  g->line, g->name, num_text(k, a, sizeof a), write ? "scrive" : "legge",
                  where, how, g->name, num_text(other, b, sizeof b));
    }
    if (write)
    {
      sg->has_w = 1;
      sg->w = k;
    }
    else if (sg->nr < 2 && !(sg->nr == 1 && sg->r[0] == k))
      sg->r[sg->nr++] = k;
  }
  return 0;
}

// Una load, una store, una copy dentro un forall: le parole dei suoi n byte.
static int check_access(const IrOp* o, int obj, Num addr, int n, int write)
{
  uint32_t first = (uint32_t)addr / 4, last = ((uint32_t)addr + (uint32_t)n - 1) / 4;
  for (uint32_t w = first; w <= last; ++w)
    if (touch(o, obj, w, write)) return -1;
  return 0;
}

// "giro i=3 (0x3)", in testa a ogni giro.
static void trace_giro(const IrFunc* f, const Giro* g)
{
  if (!g_trace) return;
  char l[VC_NAME + 120], b[96];
  snprintf(l, sizeof l, "%*sgiro %s=%s", 2 + 4 * g_depth, "", f->vars[g->var].name,
           both_text(g->cur, f->vty[g->var], b, sizeof b));
  trace_line(l);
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
  for (int k = 0; k < f->nlocals; ++k)      // le locali in memoria, mai scritte
  {
    uint32_t at = (g_loc_top + 15u) & ~15u;
    if (g_nloc == MAX_LOCALI ||
        (uint64_t)at + (uint64_t)f->lsize[k] + MEM_GAP > (uint64_t)MEM_BASE + MEM_BYTES)
      return vc_fail(f->nops ? ops[0].line : 0, "esegui-ir: le locali delle chiamate superano "
                     "la memoria dell'interprete (il caso %s)", g_case);
    Locale* lo = &g_loc[g_nloc++];
    lo->base  = at;
    lo->size  = f->lsize[k];
    lo->name  = f->lname[k];
    lo->depth = g_ngiri;
    memset(&g_scritto[at - MEM_BASE], 0, (size_t)f->lsize[k]);
    g_loc_top = at + (uint32_t)f->lsize[k] + MEM_GAP;
  }
  for (int i = 0; i < f->nparams; ++i)      // un parametro in memoria nasce scritto
    if (f->vloc[i])
    {
      uint32_t at = g_loc[g_nloc - f->nlocals + f->vloc[i] - 1].base - MEM_BASE;
      uint32_t w = (uint32_t)(uint64_t)args[i];
      for (int b = 0; b < 4; ++b) g_mem[at + (uint32_t)b] = (uint8_t)(w >> (8 * b));
      memset(&g_scritto[at], 1, 4);
    }

  int pc = 0;
  for (;;)
  {
    const IrOp* o = &ops[pc++];
    if (o->op == IR_LABEL)
    {
      if (g_trace)                          // dove si arriva: L1:
      {
        char l[48];
        snprintf(l, sizeof l, "%*sL%d:", 4 * g_depth, "", o->label);
        trace_line(l);
      }
      continue;
    }
    if (++g_steps > TETTO_PASSI)
      return stop(o, "piu' di %ld istruzioni: un ciclo che non finisce?", TETTO_PASSI);
    Num a = value(vars, temps, o->a), b = value(vars, temps, o->b), r = 0;
    int has_d = o->d.kind != VA_CONST;
    const char* tail = NULL;
    char jump[32];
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
        tail = "non salta";
        if (compare(o->cmp, a, b))
        {
          pc = g_label_pos[o->label];
          snprintf(jump, sizeof jump, "salta a L%d", o->label);
          tail = jump;
        }
        break;
      case IR_CALL:
      {
        int fi = g_ir->ffunc[o->callee];
        if (fi < 0)
          return stop(o, "chiamata a '%s': il corpo e' in assembly, e l'interprete non "
                      "lo ha", g_ir->fname[o->callee]);
        Num in[VC_MAX_PARAM];
        for (int i = 0; i < o->nargs; ++i) in[i] = value(vars, temps, o->args[i]);
        trace(f, o, vars, temps, 0, 0, NULL);
        ++g_depth;
        if (run(&g_ir->func[fi], in, &r)) return -1;
        if (g_trace && g_ir->func[fi].ret.kind != IK_NONE)   // al ritorno: -> valore
        {
          char l[128], v[96];
          snprintf(l, sizeof l, "%*s-> %s", 4 * g_depth, "",
                   both_text(r, g_ir->func[fi].ret, v, sizeof v));
          trace_line(l);
        }
        --g_depth;
        break;
      }
      case IR_RET:
      case IR_RET_VOID:
        trace(f, o, vars, temps, 0, 0, NULL);
        if (o->op == IR_RET) *ret = a;
        g_sp -= need;
        g_nloc -= f->nlocals;               // le sue locali muoiono
        return 0;
      case IR_ADDR:
        r = g_base[o->sym];
        break;
      case IR_ADDRLOCAL:                    // la locale sym di questa chiamata
        r = g_loc[g_nloc - f->nlocals + o->sym].base;
        break;
      case IR_LOAD:
      case IR_STORE:
      {
        char t[48];
        Num addr = a + o->off;
        int obj = object_at(addr, 4);
        if (obj < 0)
          return stop(o, "accesso a %s: fuori da ogni oggetto", num_text(addr, t, sizeof t));
        if (o->op == IR_STORE ? writable(o, obj) : readable(o, obj, addr, 4)) return -1;
        if (g_ngiri && check_access(o, obj, addr, 4, o->op == IR_STORE)) return -1;
        uint8_t* p = &g_mem[(uint32_t)addr - MEM_BASE];
        if (o->op == IR_STORE)
        {
          uint32_t w = (uint32_t)(uint64_t)b;   // s32: i bit di b modulo 2^32
          for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(w >> (8 * i));
          if (obj >= g_ir->nglob) memset(&g_scritto[(uint32_t)addr - MEM_BASE], 1, 4);
          break;
        }
        uint32_t w = 0;
        for (int i = 0; i < 4; ++i) w |= (uint32_t)p[i] << (8 * i);
        r = o->ty.kind == IK_S ? (Num)(int32_t)w : (Num)w;
        break;
      }
      case IR_COPY:                         // n byte da b ad a
      {
        char t[48], u[VC_NAME + 16], w[VC_NAME + 16];
        int n = o->off;
        if (a != b && a < b + n && b < a + n)
          return stop(o, "copy di %d byte da %s a %s: i due blocchi si sovrappongono in parte",
                      n, where_text(b, u, sizeof u), where_text(a, w, sizeof w));
        int os = object_at(b, n), od = object_at(a, n);
        if (os < 0)
          return stop(o, "copy di %d byte da %s: fuori da ogni oggetto", n,
                      num_text(b, t, sizeof t));
        if (od < 0)
          return stop(o, "copy di %d byte a %s: fuori da ogni oggetto", n,
                      num_text(a, t, sizeof t));
        if (readable(o, os, b, n) || writable(o, od)) return -1;
        if (g_ngiri && (check_access(o, os, b, n, 0) || check_access(o, od, a, n, 1)))
          return -1;
        memmove(&g_mem[(uint32_t)a - MEM_BASE], &g_mem[(uint32_t)b - MEM_BASE], (size_t)n);
        if (od >= g_ir->nglob) memset(&g_scritto[(uint32_t)a - MEM_BASE], 1, (size_t)n);
        break;
      }
      case IR_ZERO:                         // n byte a zero da a (§3.148)
      {
        char t[48];
        int n = o->off, od = object_at(a, n);
        if (od < 0)
          return stop(o, "zero di %d byte a %s: fuori da ogni oggetto", n,
                      num_text(a, t, sizeof t));
        if (writable(o, od) || (g_ngiri && check_access(o, od, a, n, 1))) return -1;
        memset(&g_mem[(uint32_t)a - MEM_BASE], 0, (size_t)n);
        if (od >= g_ir->nglob) memset(&g_scritto[(uint32_t)a - MEM_BASE], 1, (size_t)n);
        break;
      }
      case IR_FORALL:
      {
        trace(f, o, vars, temps, 0, 0, a < b ? NULL : "nessun giro");
        if (a >= b)                         // nessun giro
        {
          pc = g_forall_end[f->first + pc - 1] + 1;
          continue;
        }
        if (g_ngiri == LIVELLI_ESEGUI)
          return stop(o, "piu' di %d forall uno dentro l'altro, anche attraverso le chiamate",
                      LIVELLI_ESEGUI);
        Giro* g = &g_giro[g_ngiri++];
        vars[o->d.n] = a;
        g->var  = o->d.n;
        g->name = f->vars[o->d.n].name;
        g->cur  = a;
        g->end  = b;
        g->body = pc;
        g->inst = ++g_inst;
        g->line = o->line;
        trace_giro(f, g);
        continue;
      }
      case IR_ENDFORALL:
      {
        Giro* g = &g_giro[g_ngiri - 1];
        if (++g->cur < g->end)              // il giro dopo
        {
          vars[g->var] = g->cur;
          pc = g->body;
          trace_giro(f, g);
          continue;
        }
        if (--g_ngiri == 0) ombra_clear();   // l'indice e le var del giro finiscono
        trace(f, o, vars, temps, 0, 0, NULL);
        continue;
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
    if (o->op != IR_CALL) trace(f, o, vars, temps, has_d, r, tail);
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
  if (g_trace)                              // la chiamata in testa, com'e' scritta
  {
    if (g_trace_lines) trace_line("");
    trace_line(text);
  }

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

  Num r = 0;
  char b[96], l[100];
  g_steps = 0;
  g_sp = 0;
  g_depth = 0;
  g_ngiri = 0;
  g_nloc = 0;
  g_loc_top = g_loc_base;
  ombra_clear();
  if (run(&g_ir->func[g_ir->ffunc[c]], args, &r)) return -1;
  if (g_trace)                              // il risultato in fondo
  {
    snprintf(l, sizeof l, "= %s", both_text(r, g_ir->fret[c], b, sizeof b));
    trace_line(l);
  }
  if (g_trace != stdout) printf("%s\n", num_text(r, b, sizeof b));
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
  g_loc_base = next;                        // poi le locali delle chiamate
  for (int i = 0; i < ir->nfunc; ++i)       // ogni forall e il suo endforall
  {
    int open[VC_FORALL_LIVELLI], n = 0;
    const IrFunc* f = &ir->func[i];
    for (int k = f->first; k < f->first + f->nops; ++k)
      if (ir->op[k].op == IR_FORALL && n < VC_FORALL_LIVELLI) open[n++] = k;
      else if (ir->op[k].op == IR_ENDFORALL && n) g_forall_end[open[--n]] = k - f->first;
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

  if (traccia && strcmp(traccia, "-") == 0)
    g_trace = stdout;                       // sullo schermo, al posto dei numeri
  else if (traccia)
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
  if (g_trace && (g_trace == stdout ? fflush(g_trace) : fclose(g_trace)))
  {
    fprintf(stderr, "vc --esegui-ir: errore scrivendo %s\n", traccia);
    rc = -1;
  }
  g_trace = NULL;
  return rc;
}
