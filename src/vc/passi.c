// ---------------------------------------------------------------------------
//  passi.c — i passi fra l'IR e il backend (01/01/2027, §3.142).
//
//  Il compilatore a piu' passi (docs/proposta-vc.md, sezione 8): ognuno
//  prende un IR e ne da' un altro, e dopo ognuno il verificatore. Oggi uno.
//
//  FORALL -> CICLO. Il backend scalare ignora il permesso del forall: ne fa
//  un ciclo in avanti, come il while di lower.c, e il backend non lo vede.
//
//      forall i in [a, b)              i = a
//        corpo                     Ltop:
//      endforall                       if i >= b goto Lfine
//                                      corpo
//                                      tN: u33 = add i, 1
//                                      i = wrap.u32 tN
//                                      goto Ltop
//                                  Lfine:
//
//  (s33 e wrap.s32 con un indice s32.) b si rilegge a ogni giro: e' una
//  costante o una variabile che il corpo non scrive, e non e' l'indice, che
//  negli estremi non si vede (il verificatore), quindi vale sempre quanto
//  all'ingresso. Il wrap non riduce mai: i + 1 <= b. L'indice e le
//  variabili del giro (§3.143) diventano variabili della funzione: dopo il
//  ciclo nessuno le legge, perche' non si vedevano. Le righe nuove hanno la
//  riga del forall o dell'endforall. Le etichette e i temporanei nuovi
//  vengono dopo quelli che ci sono.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

typedef struct
{
  IrUnit* ir;
  int     line;
} Out;

static int emit(Out* x, IrOp o)
{
  if (x->ir->nops == VC_MAX_IR)
    return vc_fail(x->line, "forall -> ciclo: piu' di %d istruzioni", VC_MAX_IR);
  o.line = x->line;
  x->ir->op[x->ir->nops++] = o;
  return 0;
}

static IrOp blank(IrOpKind op)
{
  IrOp o;
  memset(&o, 0, sizeof o);
  o.op = op;
  o.d.kind = VA_CONST;
  o.a.kind = VA_CONST;
  o.b.kind = VA_CONST;
  return o;
}

static int new_label(Out* x)
{
  if (x->ir->nlabels == VC_MAX_IR)
    return vc_fail(x->line, "forall -> ciclo: piu' di %d etichette", VC_MAX_IR);
  return ++x->ir->nlabels;
}

int vc_forall_ciclo(const IrUnit* in, IrUnit* out)
{
  *out = *in;
  out->nops = 0;
  Out x = { out, 0 };
  for (int i = 0; i < in->nfunc; ++i)
  {
    IrFunc* f = &out->func[i];
    memset(f->vscope, 0, sizeof f->vscope); // tutte della funzione
    const IrOp* ops = &in->op[in->func[i].first];
    int n = in->func[i].nops;
    // i forall aperti: l'etichetta in cima, quella in fondo, la riga
    int top[VC_FORALL_LIVELLI], end[VC_FORALL_LIVELLI], at[VC_FORALL_LIVELLI], nopen = 0;
    f->first = out->nops;
    for (int k = 0; k < n; ++k)
    {
      const IrOp* o = &ops[k];
      x.line = o->line;
      if (o->op == IR_FORALL)
      {
        IrOp m = blank(IR_MOV);             // i = a
        m.d = o->d;
        m.a = o->a;
        m.ty = f->vty[o->d.n];
        IrOp lab = blank(IR_LABEL);         // Ltop:
        IrOp br = blank(IR_BR);             // if i >= b goto Lfine
        br.a = o->d;
        br.b = o->b;
        br.cty = f->vty[o->d.n];
        br.cmp = CMP_GE;
        if ((lab.label = new_label(&x)) < 0 || (br.label = new_label(&x)) < 0) return -1;
        top[nopen] = lab.label;
        end[nopen] = br.label;
        at[nopen++] = k;
        if (emit(&x, m) || emit(&x, lab) || emit(&x, br)) return -1;
        continue;
      }
      if (o->op == IR_ENDFORALL)
      {
        const IrOp* fa = &ops[at[--nopen]];
        IrType it = f->vty[fa->d.n];
        IrOp add = blank(IR_ADD);           // tN: u33 = add i, 1
        add.d.kind = VA_TEMP;
        add.d.n = ++f->ntemps;
        add.a = fa->d;
        add.b.value = 1;
        add.ty = it;
        add.ty.bits = it.bits + 1;
        IrOp wrap = blank(IR_WRAP);         // i = wrap.u32 tN
        wrap.d = fa->d;
        wrap.a = add.d;
        wrap.ty = it;
        IrOp jmp = blank(IR_JMP);           // goto Ltop
        jmp.label = top[nopen];
        IrOp lab = blank(IR_LABEL);         // Lfine:
        lab.label = end[nopen];
        if (emit(&x, add) || emit(&x, wrap) || emit(&x, jmp) || emit(&x, lab)) return -1;
        continue;
      }
      if (emit(&x, *o)) return -1;
    }
    f->nops = out->nops - f->first;
  }
  return 0;
}
