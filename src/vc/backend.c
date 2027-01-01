// ---------------------------------------------------------------------------
//  backend.c — la fase 4 di vc: dall'IR al .vasm (27/12/2026, §3.126; i salti
//  e le locali §3.127; sint32 §3.128; le chiamate e il frame §3.130; la
//  memoria e le globali §3.131; mul §3.133; l'IR esatto §3.138).
//
//  L'IR e' esatto (docs/proposta-vc.md, sezione 8): un valore e' un numero
//  col suo tipo, e il segno di un confronto, di una load, di un wrap viene
//  dal tipo. Nei registri a 64 bit un u32 sta esteso con zeri e un s32
//  esteso col segno; un valore esatto (u33, s33, u64, s64) ci sta intero,
//  e uno piu' largo di 64 bit e' un errore interno. wrap.u32 e wrap.s32
//  sono due shift (slli 32, poi srli o srai 32), e i confronti a 64 bit
//  danno quelli a 32 -- sltu e i salti senza segno per u32, ptr e bool, slt
//  e quelli col segno per s32.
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
//  LA CASA DI UNA VARIABILE (deciso il 27/12, §3.130). Ogni variabile ha una
//  casa fissa per tutta la funzione, cosi' attraversa i salti -- anche quello
//  all'indietro di un while -- senza calcolare niente sul grafo:
//
//    una foglia     i parametri restano in r1..r4; le locali, nell'ordine in
//                   cui nascono, in r5..r7, poi in r10..r13, poi nelle celle
//    chi chiama     r1..r9 li sporca il chiamato: tutte le variabili, prima i
//                   parametri, in r10..r13 e poi nelle celle. All'ingresso i
//                   parametri si spostano da r1..r4 alla loro casa
//
//  La casa si sceglie per ordine di nascita, non per quante volte si usa: e'
//  un limite, da misurare.
//
//  I TEMPORANEI prendono i registri liberi fra r5 e r9. Vivono dentro una
//  istruzione di VC (lower.c), dove i salti vanno solo in avanti e nessuna
//  chiamata li attraversa: basta l'ordine delle righe. Un temporaneo prende il
//  registro alla prima scrittura e lo libera all'ultimo uso; un registro di
//  passaggio (una costante in un confronto, una variabile da caricare da una
//  cella) vive solo dentro un'operazione. Tutti e due si liberano PRIMA che
//  la stessa operazione scelga quello del risultato: le sequenze qui sotto
//  leggono gli operandi prima di scrivere la destinazione. Se i registri non
//  bastano e' un errore.
//
//  IL FRAME. Serve a chi chiama (r15), a chi usa r10..r13, a chi ha celle:
//
//      +0          r15, se la funzione chiama
//      poi         r10..r13 usati, nell'ordine
//      poi         le celle, una per variabile
//      poi         le locali in memoria (§3.145), ognuna della sua misura,
//                  allineata a 4; la zona si arrotonda a 8
//
//  8 byte ciascuno: sd e ld salvano il registro intero, e la macchina non
//  chiede allineamento (machine.c). Una foglia con una locale in memoria ha un
//  frame. addrlocal m e' addi d, r14, off; copy si srotola parola per parola,
//  lwu e sw con un registro di passaggio; zero e' una sw r0 per parola. Il prologo apre il frame e salva; ogni
//  return rimette i registri, chiude il frame e torna. La misura e' scritta
//  in un commento: lo stack e' del programmatore.
//
//  LA MEMORIA (§3.131). addr g e' `li r, g`; load.s32 e' lw, le altre load
//  (u32, ptr, bool) lwu; store.T e' sw, con l'offset come immediato. Le globali definite nel file
//  stanno in .data, con .space (che conta parole: ogni globale oggi e' fatta
//  di parole) e .global se non sono static; quelle extern usate diventano un
//  .extern. Partono a zero, come tutto il .data.
//
//  Le etichette sono _L1, _L2...: un nome _X e' dell'implementazione (C11
//  7.1.3), e vc lo rifiuta nei sorgenti. Una static di una funzione, f.x
//  nell'IR (§3.147), e' _S1, _S2... nell'ordine: l'assemblatore leggerebbe
//  f.x come il campo di una struttura. Il nome dell'IR sta in commento.
//
//  Il .vasm si legge: ogni riga di VC sta in commento sopra le sue
//  istruzioni.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

#define FIRST_TEMP_REG   5
#define LAST_TEMP_REG    9
#define LAST_LEAF_LOCAL  7      // una foglia tiene le locali in r5..r7
#define FIRST_SAVED_REG  10
#define LAST_SAVED_REG   13

// Il simbolo di una globale nel .vasm: il suo nome, o _Sk per una static di
// una funzione (col punto nel nome), la k-esima nel file.
static const char* sym_of(const IrUnit* ir, int g)
{
  static char buf[16];
  if (!strchr(ir->gname[g], '.')) return ir->gname[g];
  int k = 0;
  for (int i = 0; i <= g; ++i) k += strchr(ir->gname[i], '.') != NULL;
  snprintf(buf, sizeof buf, "_S%d", k);
  return buf;
}

static int g_last_use[VC_MAX_IR + 1];   // per temporaneo: l'ultima operazione che lo legge
static int g_reg_of[VC_MAX_IR + 1];     // per temporaneo: il suo registro, 0 se non ne ha

typedef struct
{
  const IrUnit* ir;
  const IrFunc* f;
  FILE*         out;
  int           leaf;
  int           busy[16];
  int           home_reg[VC_MAX_VARS];  // la casa: un registro...
  int           home_off[VC_MAX_VARS];  // ...o, se home_reg e' 0, una cella
  int           saved[LAST_SAVED_REG - FIRST_SAVED_REG + 1];
  int           nsaved;
  int           ncells;
  int           loc_off[VC_MAX_LOCALS]; // le locali in memoria, nel frame
  int           frame;                  // byte; 0 se non c'e'
  int           scratch[4];             // i registri di passaggio dell'operazione
  int           nscratch;
  int           line;                   // la riga dell'operazione, per gli errori
} Gen;

static int alloc_reg(Gen* g)
{
  for (int r = FIRST_TEMP_REG; r <= LAST_TEMP_REG; ++r)
    if (!g->busy[r]) { g->busy[r] = 1; return r; }
  return vc_fail(g->line, "l'espressione chiede piu' registri di quanti ne restano "
                 "fra r%d e r%d", FIRST_TEMP_REG, LAST_TEMP_REG);
}

static int scratch_reg(Gen* g)
{
  int r = alloc_reg(g);
  if (r > 0) g->scratch[g->nscratch++] = r;
  return r;
}

// Un valore in un registro, per leggerlo: un temporaneo e' gia' nel suo, una
// variabile nella sua casa o caricata dalla cella, una costante in un registro
// di passaggio (lo zero e' r0).
static int use_reg(Gen* g, Val v)
{
  if (v.kind == VA_TEMP) return g_reg_of[v.n];
  if (v.kind == VA_VAR)
  {
    if (g->home_reg[v.n]) return g->home_reg[v.n];
    int r = scratch_reg(g);
    if (r > 0) fprintf(g->out, "  ld r%d, %d(r14)\n", r, g->home_off[v.n]);
    return r;
  }
  if (v.value == 0) return 0;
  int r = scratch_reg(g);
  if (r > 0) fprintf(g->out, "  li r%d, %llu\n", r, (unsigned long long)v.value);
  return r;
}

// Le case delle variabili, e la forma del frame.
static void plan_frame(Gen* g)
{
  const IrFunc* f = g->f;
  int next_local = FIRST_TEMP_REG, next_saved = FIRST_SAVED_REG;
  for (int v = 0; v < f->nvars; ++v)
  {
    g->home_reg[v] = 0;
    g->home_off[v] = 0;
    if (f->vloc[v]) continue;               // in memoria: nessuna casa (§3.146)
    if (g->leaf && v < f->nparams)
      g->home_reg[v] = v + 1;
    else if (g->leaf && next_local <= LAST_LEAF_LOCAL)
      g->home_reg[v] = next_local++;
    else if (next_saved <= LAST_SAVED_REG)
    {
      g->home_reg[v] = next_saved;
      g->saved[g->nsaved++] = next_saved++;
    }
    else
      g->home_off[v] = -1 - g->ncells++;  // la cella: lo spiazzamento dopo
  }
  int base = 8 * ((g->leaf ? 0 : 1) + g->nsaved);
  for (int v = 0; v < f->nvars; ++v)
    if (!g->home_reg[v] && !f->vloc[v]) g->home_off[v] = base + 8 * (-1 - g->home_off[v]);
  int zone = base + 8 * g->ncells, size = 0;
  for (int k = 0; k < f->nlocals; ++k)
  {
    g->loc_off[k] = zone + size;
    size += f->lsize[k];                    // un multiplo di 4: la prossima e' allineata
  }
  g->frame = zone + ((size + 7) & ~7);
  for (int v = 0; v < f->nvars; ++v)
    if (g->home_reg[v] >= FIRST_TEMP_REG && g->home_reg[v] <= LAST_TEMP_REG)
      g->busy[g->home_reg[v]] = 1;
}

// Salva (sd) o rimette (ld) r15 e i registri r10..r13 usati.
static void save_restore(Gen* g, const char* mn)
{
  if (!g->leaf) fprintf(g->out, "  %s r15, 0(r14)\n", mn);
  for (int i = 0; i < g->nsaved; ++i)
    fprintf(g->out, "  %s r%d, %d(r14)\n", mn, g->saved[i], 8 * ((g->leaf ? 0 : 1) + i));
}

static void emit_prologue(Gen* g)
{
  const IrFunc* f = g->f;
  if (!g->frame)
  {
    fprintf(g->out, "; foglia, senza frame\n");
    return;
  }
  fprintf(g->out, "; frame di %d byte:%s", g->frame, g->leaf ? "" : " r15");
  for (int i = 0; i < g->nsaved; ++i) fprintf(g->out, " r%d", g->saved[i]);
  if (g->ncells) fprintf(g->out, ", %d cell%s", g->ncells, g->ncells == 1 ? "a" : "e");
  for (int k = 0; k < f->nlocals; ++k)
    fprintf(g->out, "%s%s %d byte", !g->leaf || g->nsaved || g->ncells || k ? ", " : " ",
            f->lname[k], f->lsize[k]);
  fprintf(g->out, "\n  addi r14, r14, -%d\n", g->frame);
  save_restore(g, "sd");
  for (int v = 0; v < f->nparams; ++v)      // un parametro in memoria: dritto li'
    if (f->vloc[v])
      fprintf(g->out, "  sw r%d, %d(r14)\n", v + 1, g->loc_off[f->vloc[v] - 1]);
  if (g->leaf) return;
  for (int v = 0; v < f->nparams; ++v)
  {
    if (f->vloc[v]) continue;
    if (g->home_reg[v])
      fprintf(g->out, "  mov r%d, r%d\n", g->home_reg[v], v + 1);
    else
      fprintf(g->out, "  sd r%d, %d(r14)\n", v + 1, g->home_off[v]);
  }
}

// Il ritorno: il valore in r1 (prima di rimettere r10..r13, dove puo'
// abitare), poi l'epilogo e ret.
static int emit_return(Gen* g, const Val* v)
{
  if (v && v->kind == VA_CONST)
    fprintf(g->out, "  li r1, %llu\n", (unsigned long long)v->value);
  else if (v && v->kind == VA_VAR && !g->home_reg[v->n])
    fprintf(g->out, "  ld r1, %d(r14)\n", g->home_off[v->n]);
  else if (v)
  {
    int r = use_reg(g, *v);
    if (r != 1) fprintf(g->out, "  mov r1, r%d\n", r);
  }
  if (g->frame)
  {
    save_restore(g, "ld");
    fprintf(g->out, "  addi r14, r14, %d\n", g->frame);
  }
  fprintf(g->out, "  ret\n");
  return 0;
}

// Una chiamata: gli argomenti in r1..r4, call, il risultato da r1 alla
// destinazione. Chi chiama non ha variabili in r1..r9 (sono tutte in
// r10..r13 o nelle celle), e i temporanei degli argomenti muoiono qui: si
// scrivono r1..r4 senza pestare niente.
static int emit_call(Gen* g, const IrOp* o, int k)
{
  for (int i = 0; i < o->nargs; ++i)
  {
    Val a = o->args[i];
    int r = i + 1;
    if (a.kind == VA_CONST)
      fprintf(g->out, "  li r%d, %llu\n", r, (unsigned long long)a.value);
    else if (a.kind == VA_VAR && !g->home_reg[a.n])
      fprintf(g->out, "  ld r%d, %d(r14)\n", r, g->home_off[a.n]);
    else
    {
      int s = a.kind == VA_TEMP ? g_reg_of[a.n] : g->home_reg[a.n];
      if (s != r) fprintf(g->out, "  mov r%d, r%d\n", r, s);
    }
    if (a.kind == VA_TEMP && g_last_use[a.n] == k) g->busy[g_reg_of[a.n]] = 0;
  }
  for (int r = FIRST_TEMP_REG; r <= LAST_TEMP_REG; ++r)
    if (g->busy[r])
      return vc_fail(g->line, "backend: r%d occupato attraverso una chiamata", r);
  fprintf(g->out, "  call %s\n", g->ir->fname[o->callee]);
  if (o->d.kind == VA_TEMP)
  {
    int rd = alloc_reg(g);
    if (rd < 0) return -1;
    g_reg_of[o->d.n] = rd;
    fprintf(g->out, "  mov r%d, r1\n", rd);
    if (g_last_use[o->d.n] < k) g->busy[rd] = 0;
  }
  else if (o->d.kind == VA_VAR)
  {
    if (g->home_reg[o->d.n])
      fprintf(g->out, "  mov r%d, r1\n", g->home_reg[o->d.n]);
    else
      fprintf(g->out, "  sd r1, %d(r14)\n", g->home_off[o->d.n]);
  }
  return 0;
}

// copy [a], [b], n: n/4 parole, ognuna con lwu e sw in un registro di
// passaggio, preso dopo i due indirizzi.
static int emit_copy(Gen* g, const IrOp* o, int k)
{
  int ra = use_reg(g, o->a), rb, rt;
  if (ra < 0 || (rb = use_reg(g, o->b)) < 0 || (rt = alloc_reg(g)) < 0) return -1;
  for (int i = 0; i < o->off; i += 4)
  {
    fprintf(g->out, "  lwu r%d, %d(r%d)\n", rt, i, rb);
    fprintf(g->out, "  sw r%d, %d(r%d)\n", rt, i, ra);
  }
  g->busy[rt] = 0;
  if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) g->busy[g_reg_of[o->a.n]] = 0;
  if (o->b.kind == VA_TEMP && g_last_use[o->b.n] == k) g->busy[g_reg_of[o->b.n]] = 0;
  for (int i = 0; i < g->nscratch; ++i) g->busy[g->scratch[i]] = 0;
  return 0;
}

// zero [a], n: una sw r0 per parola (§3.148).
static int emit_zero(Gen* g, const IrOp* o, int k)
{
  int ra = use_reg(g, o->a);
  if (ra < 0) return -1;
  for (int i = 0; i < o->off; i += 4) fprintf(g->out, "  sw r0, %d(r%d)\n", i, ra);
  if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) g->busy[g_reg_of[o->a.n]] = 0;
  for (int i = 0; i < g->nscratch; ++i) g->busy[g->scratch[i]] = 0;
  return 0;
}

// rd = ra + b, ra - b, ... con le costanti come immediati.
static void emit_add(Gen* g, int rd, Val a, int ra, Val b, int rb)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(g->out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, ra, (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, rb, (unsigned long long)a.value);
  else
    fprintf(g->out, "  add r%d, r%d, r%d\n", rd, ra, rb);
}

// Le costanti sono al piu' 2^32-1, quindi -c sta sempre in un immediato a 64
// bit.
static void emit_sub(Gen* g, int rd, Val a, int ra, Val b, int rb)
{
  if (a.kind == VA_CONST && b.kind == VA_CONST)
  {
    fprintf(g->out, "  li r%d, %llu\n", rd, (unsigned long long)a.value);
    fprintf(g->out, "  addi r%d, r%d, -%llu\n", rd, rd, (unsigned long long)b.value);
  }
  else if (b.kind == VA_CONST)
    fprintf(g->out, "  addi r%d, r%d, -%llu\n", rd, ra, (unsigned long long)b.value);
  else if (a.kind == VA_CONST)
  {
    // rd puo' essere il registro di b: prima si nega b, poi si aggiunge a
    fprintf(g->out, "  sub r%d, r0, r%d\n", rd, rb);
    fprintf(g->out, "  addi r%d, r%d, %llu\n", rd, rd, (unsigned long long)a.value);
  }
  else
    fprintf(g->out, "  sub r%d, r%d, r%d\n", rd, ra, rb);
}

// rd = (ra cmp rb), 0 o 1, col segno di ty. La macchina ha slt e sltu; gli
// altri si fanno da li': gt scambia gli operandi, ge e le sono 1 - il
// contrario, ne e' 0 < a-b.
static void emit_set(Gen* g, int rd, Cmp cmp, IrType ty, int ra, int rb)
{
  FILE* out = g->out;
  const char* slt = ty.kind == IK_S ? "slt" : "sltu";
  switch (cmp)
  {
    case CMP_LT: fprintf(out, "  %s r%d, r%d, r%d\n", slt, rd, ra, rb); return;
    case CMP_GT: fprintf(out, "  %s r%d, r%d, r%d\n", slt, rd, rb, ra); return;
    case CMP_GE: fprintf(out, "  %s r%d, r%d, r%d\n", slt, rd, ra, rb); break;
    case CMP_LE: fprintf(out, "  %s r%d, r%d, r%d\n", slt, rd, rb, ra); break;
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

// Il salto di un confronto, col segno di ty.
static const char* branch_mn(Cmp cmp, IrType ty)
{
  int s = ty.kind == IK_S;
  switch (cmp)
  {
    case CMP_EQ: return "beq";
    case CMP_NE: return "bne";
    case CMP_LT: return s ? "blt" : "bltu";
    case CMP_LE: return s ? "ble" : "bleu";
    case CMP_GT: return s ? "bgt" : "bgtu";
    default:     return s ? "bge" : "bgeu";
  }
}

static int emit_func(const IrUnit* ir, const IrFunc* f, FILE* out)
{
  const IrOp* ops = &ir->op[f->first];
  static Gen g;
  memset(&g, 0, sizeof g);
  g.ir   = ir;
  g.f    = f;
  g.out  = out;
  g.leaf = 1;
  for (int k = 0; k < f->nops; ++k)
    if (ops[k].op == IR_CALL) g.leaf = 0;

  for (int t = 0; t <= f->ntemps; ++t)
  {
    g_last_use[t] = -1;
    g_reg_of[t]   = 0;
  }
  for (int k = 0; k < f->nops; ++k)
  {
    if (ops[k].a.kind == VA_TEMP) g_last_use[ops[k].a.n] = k;
    if (ops[k].b.kind == VA_TEMP) g_last_use[ops[k].b.n] = k;
    for (int i = 0; i < ops[k].nargs; ++i)
      if (ops[k].args[i].kind == VA_TEMP) g_last_use[ops[k].args[i].n] = k;
  }

  plan_frame(&g);
  fprintf(out, "\n  .global %s\n%s:\n", f->name, f->name);
  emit_prologue(&g);

  int line = 0;
  for (int k = 0; k < f->nops; ++k)
  {
    const IrOp* o = &ops[k];
    g.line = o->line;
    g.nscratch = 0;
    if (o->op == IR_LABEL)
    {
      fprintf(out, "_L%d:\n", o->label);
      continue;
    }
    if ((o->ty.kind == IK_U || o->ty.kind == IK_S) && o->ty.bits > 64)
      return vc_fail(o->line, "backend: un valore %s non sta in un registro a 64 bit",
                     vc_ir_type_name(o->ty));
    if (o->line != line)
    {
      int len;
      const char* s = vc_src_line(o->line, &len);
      fprintf(out, "; %d: %.*s\n", o->line, len, s);
      line = o->line;
    }
    if (o->op == IR_CALL)
    {
      if (emit_call(&g, o, k)) return -1;
      continue;
    }
    if (o->op == IR_COPY || o->op == IR_ZERO)
    {
      if ((o->op == IR_COPY ? emit_copy : emit_zero)(&g, o, k)) return -1;
      continue;
    }
    if (o->op == IR_RET || o->op == IR_RET_VOID)
    {
      if (emit_return(&g, o->op == IR_RET ? &o->a : NULL)) return -1;
      if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) g.busy[g_reg_of[o->a.n]] = 0;
      for (int i = 0; i < g.nscratch; ++i) g.busy[g.scratch[i]] = 0;
      continue;
    }

    // gli operandi in un registro (le costanti di add, sub, mov e delle
    // estensioni restano immediati)...
    int ra = 0, rb = 0;
    int imm = o->op == IR_ADD || o->op == IR_SUB || o->op == IR_MOV ||
              o->op == IR_WRAP;
    if (o->a.kind != VA_CONST || !imm)
      if (o->op != IR_JMP && o->op != IR_ADDR && o->op != IR_ADDRLOCAL &&
          (ra = use_reg(&g, o->a)) < 0)
        return -1;
    if (o->op == IR_ADD || o->op == IR_SUB || o->op == IR_SET || o->op == IR_BR ||
        o->op == IR_STORE || o->op == IR_MUL)
      if (o->b.kind != VA_CONST || !imm)
        if ((rb = use_reg(&g, o->b)) < 0) return -1;
    // ...gli operandi che muoiono qui e quelli di passaggio liberano il
    // registro...
    if (o->a.kind == VA_TEMP && g_last_use[o->a.n] == k) g.busy[g_reg_of[o->a.n]] = 0;
    if (o->b.kind == VA_TEMP && g_last_use[o->b.n] == k) g.busy[g_reg_of[o->b.n]] = 0;
    for (int i = 0; i < g.nscratch; ++i) g.busy[g.scratch[i]] = 0;
    // ...prima che il risultato ne scelga uno. Una variabile in una cella si
    // calcola in un registro di passaggio e poi si scrive.
    int rd = 0, cell = -1;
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
    else if (o->d.kind == VA_VAR && g.home_reg[o->d.n])
      rd = g.home_reg[o->d.n];
    else if (o->d.kind == VA_VAR)
    {
      cell = g.home_off[o->d.n];
      if (o->op == IR_MOV && o->a.kind != VA_CONST)
      {
        fprintf(out, "  sd r%d, %d(r14)\n", ra, cell);   // dritto nella cella
        continue;
      }
      if ((rd = alloc_reg(&g)) < 0) return -1;
    }

    switch (o->op)
    {
      case IR_ADD:
        emit_add(&g, rd, o->a, ra, o->b, rb);
        break;
      case IR_SUB:
        emit_sub(&g, rd, o->a, ra, o->b, rb);
        break;
      case IR_MUL:                          // la macchina non ha muli
        fprintf(out, "  mul r%d, r%d, r%d\n", rd, ra, rb);
        break;
      case IR_WRAP:
        // i due shift della regola 16 (§3.118). Una costante, (sint32)5u, si
        // riduce qui: il registro la riceve gia' estesa.
        if (o->a.kind == VA_CONST)
        {
          uint64_t v = o->a.value & 0xFFFFFFFFu;
          if (o->ty.kind == IK_S && (v & 0x80000000u)) v |= 0xFFFFFFFF00000000u;
          fprintf(out, "  li r%d, %lld\n", rd, (long long)v);
        }
        else
        {
          fprintf(out, "  slli r%d, r%d, 32\n", rd, ra);
          fprintf(out, "  %s r%d, r%d, 32\n", o->ty.kind == IK_S ? "srai" : "srli", rd, rd);
        }
        break;
      case IR_SET:
        emit_set(&g, rd, o->cmp, o->cty, ra, rb);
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
        fprintf(out, "  %s r%d, r%d, _L%d\n", branch_mn(o->cmp, o->cty), ra, rb, o->label);
        break;
      case IR_ADDR:
        fprintf(out, "  li r%d, %s\n", rd, sym_of(ir, o->sym));
        break;
      case IR_ADDRLOCAL:
        fprintf(out, "  addi r%d, r14, %d\n", rd, g.loc_off[o->sym]);
        break;
      case IR_LOAD:
        fprintf(out, "  %s r%d, %d(r%d)\n", o->ty.kind == IK_S ? "lw" : "lwu", rd, o->off, ra);
        break;
      case IR_STORE:
        fprintf(out, "  sw r%d, %d(r%d)\n", rb, o->off, ra);
        break;
      default:
        break;
    }

    if (cell >= 0)
    {
      fprintf(out, "  sd r%d, %d(r14)\n", rd, cell);
      g.busy[rd] = 0;
    }
    // un temporaneo scritto e mai letto non tiene il registro
    if (o->d.kind == VA_TEMP && g_last_use[o->d.n] < k) g.busy[rd] = 0;
  }
  return 0;
}

int vc_backend(const IrUnit* ir, const char* origin, FILE* out)
{
  fprintf(out, "; %s compilato da vc: GENERATO, non si modifica a mano.\n", origin);
  fprintf(out, "\n  .text\n");
  // le funzioni chiamate e non definite qui, e le globali extern usate
  static int called[VC_MAX_FUNC];
  static int used[VC_MAX_GLOBAL];
  memset(called, 0, sizeof called);
  memset(used, 0, sizeof used);
  for (int k = 0; k < ir->nops; ++k)
  {
    if (ir->op[k].op == IR_CALL) called[ir->op[k].callee] = 1;
    if (ir->op[k].op == IR_ADDR) used[ir->op[k].sym] = 1;
  }
  for (int i = 0; i < ir->nfname; ++i)
    if (called[i] && !ir->fbody[i]) fprintf(out, "  .extern %s\n", ir->fname[i]);
  for (int i = 0; i < ir->nglob; ++i)
    if (used[i] && !ir->gdefined[i]) fprintf(out, "  .extern %s\n", ir->gname[i]);
  for (int i = 0; i < ir->nfunc; ++i)
    if (emit_func(ir, &ir->func[i], out)) return -1;

  int any = 0;
  for (int i = 0; i < ir->nglob; ++i)
  {
    if (!ir->gdefined[i]) continue;
    if (!any) fprintf(out, "\n  .data\n");
    any = 1;
    if (strchr(ir->gname[i], '.'))          // una static: il nome dell'IR
      fprintf(out, "; %s, %d byte\n", ir->gname[i], ir->gsize[i]);
    if (!ir->gstatic[i]) fprintf(out, "  .global %s\n", ir->gname[i]);
    fprintf(out, "%s: .space %d\n", sym_of(ir, i), ir->gsize[i] / 4);
  }
  return 0;
}
