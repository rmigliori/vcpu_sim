// ---------------------------------------------------------------------------
//  backend.c — la fase 4 di vc: dall'IR al .vasm (27/12/2026, §3.126; i salti
//  e le locali §3.127; sint32 §3.128).
//
//  Nei registri a 64 bit un uint32 sta esteso con zeri e un sint32 esteso col
//  segno: zext32 e sext32 sono due shift (slli 32, poi srli o srai 32), e i
//  confronti a 64 bit danno quelli a 32 -- sltu e i salti senza segno per
//  uint32, slt e quelli col segno per sint32.
//
//  Il SOLO file di vc che conosce la macchina. La convenzione di chiamata
//  (docs/proposta-vc.md, sezione 8):
//
//      r1..r4     gli argomenti, nell'ordine
//      r1         il valore di ritorno
//      r1..r9     del chiamante: una chiamata li puo' sporcare
//      r10..r13   del chiamato: chi li usa li salva
//      r14 sp, r15 ra, r0 zero
//
//  I REGISTRI, NEL SECONDO PASSO. Le funzioni sono foglie.
//    - Un parametro resta nel suo registro, r1..r4, per tutta la funzione.
//    - Una locale ha un registro FISSO per tutta la funzione, da r5 in su,
//      nell'ordine in cui nasce: cosi' attraversa i salti, anche quello
//      all'indietro di un while, senza calcolare niente sul grafo.
//    - I temporanei prendono i registri che restano fino a r9. Vivono dentro
//      una istruzione di VC (lower.c), dove i salti vanno solo in avanti:
//      basta l'ordine delle righe. Un temporaneo prende il registro alla prima
//      scrittura e lo libera all'ultimo uso, PRIMA che la stessa operazione
//      scelga quello del risultato: le sequenze qui sotto leggono gli
//      operandi prima di scrivere la destinazione.
//    - Una costante che serve in un registro (un confronto) ne prende uno
//      di passaggio; lo zero e' r0.
//  Se i registri non bastano e' un errore: lo spill sullo stack e r10..r13
//  vengono con le chiamate.
//
//  Le etichette sono _L1, _L2...: un nome _X e' dell'implementazione (C11
//  7.1.3), e vc lo rifiuta nei sorgenti.
//
//  Il .vasm si legge: ogni riga di VC sta in commento sopra le sue
//  istruzioni.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

#define FIRST_LOCAL_REG  5
#define LAST_TEMP_REG    9

static int g_last_use[VC_MAX_IR + 1];   // per temporaneo: l'ultima operazione che lo legge
static int g_reg_of[VC_MAX_IR + 1];     // per temporaneo: il suo registro, 0 se non ne ha

typedef struct
{
  const IrFunc* f;
  FILE*         out;
  int           busy[16];
  int           line;                   // la riga dell'ultimo errore
} Gen;

static int reg_of(const Gen* g, Val v)
{
  if (v.kind == VA_VAR)
    return v.n < g->f->nparams ? v.n + 1 : FIRST_LOCAL_REG + (v.n - g->f->nparams);
  return g_reg_of[v.n];
}

static int alloc_reg(Gen* g)
{
  for (int r = FIRST_LOCAL_REG; r <= LAST_TEMP_REG; ++r)
    if (!g->busy[r]) { g->busy[r] = 1; return r; }
  return vc_fail(g->line, "l'espressione chiede piu' registri di quanti ne restano "
                 "(r%d..r%d, tolte le locali): lo spill sullo stack non c'e' ancora",
                 FIRST_LOCAL_REG, LAST_TEMP_REG);
}

// Un operando in un registro: il suo, r0 per lo zero, o uno di passaggio per
// una costante (*scratch, da liberare dopo l'operazione).
static int operand_reg(Gen* g, Val v, int* scratch)
{
  if (v.kind != VA_CONST) return reg_of(g, v);
  if (v.value == 0) return 0;
  int r = alloc_reg(g);
  if (r < 0) return -1;
  fprintf(g->out, "  li r%d, %llu\n", r, (unsigned long long)v.value);
  *scratch = r;
  return r;
}

static void emit_add(Gen* g, int rd, Val a, Val b)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(g->out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, reg_of(g, a), (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, reg_of(g, b), (unsigned long long)a.value);
  else
    fprintf(g->out, "  add r%d, r%d, r%d\n", rd, reg_of(g, a), reg_of(g, b));
}

// Le costanti sono uint32, quindi -c sta sempre in un immediato a 64 bit.
static void emit_sub(Gen* g, int rd, Val a, Val b)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(g->out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(g->out, "  addi r%d, r%d, -%llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, -%llu\n", rd, reg_of(g, a), (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
  {
    // rd puo' essere il registro di b: prima si nega b, poi si aggiunge a
    fprintf(g->out, "  sub r%d, r0, r%d\n", rd, reg_of(g, b));
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)a.value);
  }
  else
    fprintf(g->out, "  sub r%d, r%d, r%d\n", rd, reg_of(g, a), reg_of(g, b));
}

// rd = (ra cmp rb), 0 o 1. La macchina ha slt e sltu; gli altri si fanno da
// li': gt scambia gli operandi, ge e le sono 1 - il contrario, ne e' 0 < a-b.
static void emit_set(Gen* g, int rd, Cmp cmp, int ra, int rb)
{
  FILE* out = g->out;
  switch (cmp)
  {
    case CMP_ULT: fprintf(out, "  sltu r%d, r%d, r%d\n", rd, ra, rb); return;
    case CMP_UGT: fprintf(out, "  sltu r%d, r%d, r%d\n", rd, rb, ra); return;
    case CMP_UGE: fprintf(out, "  sltu r%d, r%d, r%d\n", rd, ra, rb); break;
    case CMP_ULE: fprintf(out, "  sltu r%d, r%d, r%d\n", rd, rb, ra); break;
    case CMP_SLT: fprintf(out, "  slt r%d, r%d, r%d\n", rd, ra, rb); return;
    case CMP_SGT: fprintf(out, "  slt r%d, r%d, r%d\n", rd, rb, ra); return;
    case CMP_SGE: fprintf(out, "  slt r%d, r%d, r%d\n", rd, ra, rb); break;
    case CMP_SLE: fprintf(out, "  slt r%d, r%d, r%d\n", rd, rb, ra); break;
    case CMP_NE:
    case CMP_EQ:
      fprintf(out, "  sub r%d, r%d, r%d\n", rd, ra, rb);
      fprintf(out, "  sltu r%d, r0, r%d\n", rd, rd);
      if (cmp == CMP_NE) return;
      break;
  }
  fprintf(out, "  sub r%d, r0, r%d\n", rd, rd);       // 1 - rd
  fprintf(out, "  addi r%d, r%d, 1\n", rd, rd);
}

static const char* branch_mn(Cmp cmp)
{
  switch (cmp)
  {
    case CMP_EQ:  return "beq";
    case CMP_NE:  return "bne";
    case CMP_ULT: return "bltu";
    case CMP_ULE: return "bleu";
    case CMP_UGT: return "bgtu";
    case CMP_UGE: return "bgeu";
    case CMP_SLT: return "blt";
    case CMP_SLE: return "ble";
    case CMP_SGT: return "bgt";
    default:      return "bge";
  }
}

static int emit_func(const IrUnit* ir, const IrFunc* f, FILE* out)
{
  const IrOp* ops = &ir->op[f->first];
  Gen g;
  memset(&g, 0, sizeof g);
  g.f   = f;
  g.out = out;

  int nlocals = f->nvars - f->nparams;
  if (FIRST_LOCAL_REG + nlocals - 1 > LAST_TEMP_REG)
    return vc_fail(f->first < ir->nops ? ops[0].line : 0,
                   "'%s': %d locali, e i registri sono %d (r%d..r%d): lo spill sullo "
                   "stack non c'e' ancora", f->name, nlocals,
                   LAST_TEMP_REG - FIRST_LOCAL_REG + 1, FIRST_LOCAL_REG, LAST_TEMP_REG);
  for (int i = 0; i < nlocals; ++i) g.busy[FIRST_LOCAL_REG + i] = 1;

  for (int t = 0; t <= f->ntemps; ++t)
  {
    g_last_use[t] = -1;
    g_reg_of[t]   = 0;
  }
  for (int k = 0; k < f->nops; ++k)
  {
    if (ops[k].a.kind == VA_TEMP) g_last_use[ops[k].a.n] = k;
    if (ops[k].b.kind == VA_TEMP) g_last_use[ops[k].b.n] = k;
  }

  fprintf(out, "\n  .global %s\n%s:\n", f->name, f->name);
  int line = 0;
  for (int k = 0; k < f->nops; ++k)
  {
    const IrOp* o = &ops[k];
    g.line = o->line;
    if (o->op == IR_LABEL)
    {
      fprintf(out, "_L%d:\n", o->label);
      continue;
    }
    if (o->line != line)
    {
      int len;
      const char* s = vc_src_line(o->line, &len);
      fprintf(out, "; %d: %.*s\n", o->line, len, s);
      line = o->line;
    }

    // le costanti dei confronti, in un registro di passaggio...
    int sa = 0, sb = 0, ra = 0, rb = 0;
    if (o->op == IR_SET || o->op == IR_BR)
    {
      if ((ra = operand_reg(&g, o->a, &sa)) < 0) return -1;
      if ((rb = operand_reg(&g, o->b, &sb)) < 0) return -1;
    }
    else if (o->a.kind != VA_CONST)
      ra = reg_of(&g, o->a);
    // ...gli operandi che muoiono qui liberano il registro...
    if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) g.busy[g_reg_of[o->a.n]] = 0;
    if (o->b.kind == VA_TEMP && g_last_use[o->b.n] == k) g.busy[g_reg_of[o->b.n]] = 0;
    // ...prima che il risultato ne scelga uno
    int rd = 0;
    if (o->d.kind == VA_TEMP)
    {
      if (!g_reg_of[o->d.n])
      {
        int r = alloc_reg(&g);
        if (r < 0) return -1;
        g_reg_of[o->d.n] = r;
      }
      rd = g_reg_of[o->d.n];
    }
    else if (o->d.kind == VA_VAR)
      rd = reg_of(&g, o->d);

    switch (o->op)
    {
      case IR_ADD:
        emit_add(&g, rd, o->a, o->b);
        break;
      case IR_SUB:
        emit_sub(&g, rd, o->a, o->b);
        break;
      case IR_ZEXT32:
      case IR_SEXT32:
        // i due shift della regola 16 (§3.118). Una costante, (sint32)5u, si
        // converte qui: il registro la riceve gia' estesa.
        if (o->a.kind == VA_CONST)
        {
          uint64_t v = o->a.value & 0xFFFFFFFFu;
          if (o->op == IR_SEXT32 && (v & 0x80000000u)) v |= 0xFFFFFFFF00000000u;
          fprintf(out, "  li r%d, %lld\n", rd, (long long)v);
        }
        else
        {
          fprintf(out, "  slli r%d, r%d, 32\n", rd, ra);
          fprintf(out, "  %s r%d, r%d, 32\n", o->op == IR_ZEXT32 ? "srli" : "srai", rd, rd);
        }
        break;
      case IR_SET:
        emit_set(&g, rd, o->cmp, ra, rb);
        break;
      case IR_MOV:
        if (o->a.kind == VA_CONST)
          fprintf(out, "  li r%d, %llu\n", rd, (unsigned long long)o->a.value);
        else if (ra != rd)
          fprintf(out, "  mov r%d, r%d\n", rd, ra);
        break;
      case IR_JMP:
        fprintf(out, "  j _L%d\n", o->label);
        break;
      case IR_BR:
        fprintf(out, "  %s r%d, r%d, _L%d\n", branch_mn(o->cmp), ra, rb, o->label);
        break;
      case IR_RET:
        if (o->a.kind == VA_CONST)
          fprintf(out, "  li r1, %llu\n", (unsigned long long)o->a.value);
        else if (ra != 1)
          fprintf(out, "  mov r1, r%d\n", ra);
        fprintf(out, "  ret\n");
        break;
      case IR_LABEL:
        break;
    }

    if (sa) g.busy[sa] = 0;
    if (sb) g.busy[sb] = 0;
    // un temporaneo scritto e mai letto non tiene il registro
    if (o->d.kind == VA_TEMP && g_last_use[o->d.n] < k) g.busy[rd] = 0;
  }
  return 0;
}

int vc_backend(const IrUnit* ir, const char* origin, FILE* out)
{
  fprintf(out, "; %s compilato da vc: GENERATO, non si modifica a mano.\n", origin);
  fprintf(out, "\n  .text\n");
  for (int i = 0; i < ir->nfunc; ++i)
    if (emit_func(ir, &ir->func[i], out)) return -1;
  return 0;
}
