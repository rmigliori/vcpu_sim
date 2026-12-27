// ---------------------------------------------------------------------------
//  backend.c — la fase 4 di vc: dall'IR al .vasm (27/12/2026, §3.126).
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
//  I REGISTRI, NEL PRIMO PASSO. Le funzioni sono foglie e il codice e' una
//  riga dritta, senza salti: un parametro resta nel suo registro per tutta la
//  funzione, e i temporanei prendono r5..r9, il primo libero. Un temporaneo
//  libera il suo registro all'ultimo uso, PRIMA che la stessa operazione
//  scelga quello del risultato: le sequenze qui sotto sono scritte perche'
//  la destinazione possa coincidere con un operando. Se i cinque non bastano
//  e' un errore -- lo spill sullo stack e r10..r13 vengono quando servono.
//
//  Il .vasm si legge: ogni riga di VC sta in commento sopra le sue
//  istruzioni.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

#define FIRST_TEMP_REG  5
#define LAST_TEMP_REG   9

static int g_last_use[VC_MAX_IR + 1];   // per temporaneo: l'ultima operazione che lo legge
static int g_reg_of[VC_MAX_IR + 1];     // per temporaneo: il suo registro

static int reg_of(Val v)
{
  return v.kind == VA_PARAM ? v.n + 1 : g_reg_of[v.n];
}

static int alloc_reg(int* busy, int line)
{
  for (int r = FIRST_TEMP_REG; r <= LAST_TEMP_REG; ++r)
    if (!busy[r]) { busy[r] = 1; return r; }
  return vc_fail(line, "l'espressione chiede piu' di %d registri: "
                 "lo spill sullo stack non c'e' ancora",
                 LAST_TEMP_REG - FIRST_TEMP_REG + 1);
}

static void emit_add(FILE* out, int rd, Val a, Val b)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(out, "  addi r%d, r%d, %llu\n", rd, reg_of(a), (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
    fprintf(out, "  addi r%d, r%d, %llu\n", rd, reg_of(b), (unsigned long long)a.value);
  else
    fprintf(out, "  add r%d, r%d, r%d\n", rd, reg_of(a), reg_of(b));
}

// Le costanti sono uint32, quindi -c sta sempre in un immediato a 64 bit.
static void emit_sub(FILE* out, int rd, Val a, Val b)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(out, "  addi r%d, r%d, -%llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(out, "  addi r%d, r%d, -%llu\n", rd, reg_of(a), (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
  {
    // rd puo' essere il registro di b: prima si nega b, poi si aggiunge a
    fprintf(out, "  sub r%d, r0, r%d\n", rd, reg_of(b));
    fprintf(out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)a.value);
  }
  else
    fprintf(out, "  sub r%d, r%d, r%d\n", rd, reg_of(a), reg_of(b));
}

static int emit_func(const IrUnit* ir, const IrFunc* f, FILE* out)
{
  const IrOp* ops = &ir->op[f->first];
  int busy[16] = { 0 };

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
    if (o->line != line)
    {
      int len;
      const char* s = vc_src_line(o->line, &len);
      fprintf(out, "; %d: %.*s\n", o->line, len, s);
      line = o->line;
    }

    // gli operandi che muoiono qui liberano il registro...
    if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) busy[g_reg_of[o->a.n]] = 0;
    if (o->b.kind == VA_TEMP && g_last_use[o->b.n] == k) busy[g_reg_of[o->b.n]] = 0;
    // ...prima che il risultato ne scelga uno
    int rd = 0;
    if (o->dst)
    {
      rd = alloc_reg(busy, o->line);
      if (rd < 0) return -1;
      g_reg_of[o->dst] = rd;
      if (g_last_use[o->dst] < 0) busy[rd] = 0;
    }

    switch (o->op)
    {
      case IR_ADD:
        emit_add(out, rd, o->a, o->b);
        break;
      case IR_SUB:
        emit_sub(out, rd, o->a, o->b);
        break;
      case IR_ZEXT32:
        // i due shift della regola 16 (§3.118)
        if (o->a.kind == VA_CONST)
          fprintf(out, "  li r%d, %llu\n", rd, (unsigned long long)(o->a.value & 0xFFFFFFFFu));
        else
        {
          fprintf(out, "  slli r%d, r%d, 32\n", rd, reg_of(o->a));
          fprintf(out, "  srli r%d, r%d, 32\n", rd, rd);
        }
        break;
      case IR_RET:
        if (o->a.kind == VA_CONST)
          fprintf(out, "  li r1, %llu\n", (unsigned long long)o->a.value);
        else if (reg_of(o->a) != 1)
          fprintf(out, "  mov r1, r%d\n", reg_of(o->a));
        fprintf(out, "  ret\n");
        break;
    }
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
