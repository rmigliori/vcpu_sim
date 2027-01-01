// ---------------------------------------------------------------------------
//  main.c — vc, la riga di comando (27/12/2026, §3.126).
//
//      vc <in.c> -o <out.vasm> [--emit-ir <file>]
//      vc --check <in.c>          la sintassi e i tipi, e niente altro
//      vc --firme <in.c>          dopo i tipi, una riga per funzione su
//                                 stdout: "sint32 paga(sint32)". Le legge
//                                 tools/oracolo.py (§3.129)
//
//  Un file che finisce in .ir e' un IR scritto a mano (§3.140): lo legge
//  leggi.c al posto del lessico, del parser, dei tipi e dell'abbassamento, e
//  da li' tutto come per un .c. --check lo legge e lo verifica; --firme no,
//  perche' un IR non ha i tipi di VC.
//
//  L'IR col forall (§3.142) e' quello che vedono l'interprete e --emit-ir;
//  prima del backend il passo forall -> ciclo, e il verificatore di nuovo.
//
//  Come `vcpu_sim asm`: 0 se va bene, 1 se il sorgente ha un errore (il primo,
//  con file e riga), 2 se la riga di comando e' sbagliata. Con un errore il
//  .vasm non resta sul disco: un file a meta' sembrerebbe buono a make.
// ---------------------------------------------------------------------------
#include "vc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char* g_origin;
static char        g_src[VC_MAX_SRC + 1];
static const char* g_line_start[VC_MAX_LINES + 2];
static int         g_nlines;

// Le strutture grandi stanno qui e non sullo stack.
static TokList g_toks;
static Unit    g_unit;
static IrUnit  g_ir;
static IrUnit  g_ciclo;                     // dopo il passo forall -> ciclo

int vc_fail(int line, const char* fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "%s:%d: ", g_origin, line);
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  return -1;
}

const char* vc_src_line(int line, int* len)
{
  if (line < 1 || line > g_nlines) { *len = 0; return ""; }
  const char* s = g_line_start[line];
  while (*s == ' ' || *s == '\t') ++s;
  const char* e = s;
  while (*e && *e != '\n' && *e != '\r') ++e;
  *len = (int)(e - s);
  return s;
}

static int read_source(const char* path)
{
  FILE* f = fopen(path, "rb");
  if (!f) { fprintf(stderr, "vc: non riesco ad aprire %s\n", path); return -1; }
  size_t n = fread(g_src, 1, VC_MAX_SRC + 1, f);
  fclose(f);
  if (n > VC_MAX_SRC)
  {
    fprintf(stderr, "vc: %s supera %d byte\n", path, VC_MAX_SRC);
    return -1;
  }
  g_src[n] = '\0';
  if (strlen(g_src) != n)
  {
    fprintf(stderr, "vc: %s contiene un byte zero\n", path);
    return -1;
  }
  g_nlines = 0;
  const char* s = g_src;
  for (;;)
  {
    if (g_nlines >= VC_MAX_LINES)
    {
      fprintf(stderr, "vc: %s supera %d righe\n", path, VC_MAX_LINES);
      return -1;
    }
    g_line_start[++g_nlines] = s;
    s = strchr(s, '\n');
    if (!s || !s[1]) break;
    ++s;
  }
  return 0;
}

int main(int argc, char** argv)
{
  const char* in = NULL;
  const char* out = NULL;
  const char* ir_out = NULL;
  const char* casi = NULL;
  const char* traccia = NULL;
  int check = 0, firme = 0;
  for (int i = 1; i < argc; ++i)
  {
    if (strcmp(argv[i], "--check") == 0)                          check = 1;
    else if (strcmp(argv[i], "--firme") == 0)                     firme = 1;
    else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)          out = argv[++i];
    else if (strcmp(argv[i], "--emit-ir") == 0 && i + 1 < argc)   ir_out = argv[++i];
    else if (strcmp(argv[i], "--esegui-ir") == 0 && i + 1 < argc) casi = argv[++i];
    else if (strcmp(argv[i], "--traccia") == 0 && i + 1 < argc)   traccia = argv[++i];
    else if (argv[i][0] != '-' && !in)                            in = argv[i];
    else { in = NULL; break; }
  }
  int modes = check + firme + (casi != NULL);
  size_t len = in ? strlen(in) : 0;
  int is_ir = len > 3 && strcmp(in + len - 3, ".ir") == 0;
  if (!in || modes > 1 || (modes ? (out || ir_out) : !out) || (traccia && !casi) ||
      (is_ir && firme))
  {
    fprintf(stderr, "usage: %s <in.c|in.ir> -o <out.vasm> [--emit-ir <file>]\n"
                    "       %s --check <in.c|in.ir>\n"
                    "       %s --firme <in.c>\n"
                    "       %s <in.c|in.ir> --esegui-ir <casi> [--traccia <file|->]\n",
            argv[0], argv[0], argv[0], argv[0]);
    return 2;
  }

  g_origin = in;
  if (read_source(in)) return 1;
  if (is_ir)
  {
    if (vc_read_ir(g_src, &g_ir)) return 1;
  }
  else
  {
    if (vc_lex(g_src, &g_toks)) return 1;
    if (vc_parse(&g_toks, &g_unit)) return 1;
    if (vc_types(&g_unit)) return 1;
    if (check) return 0;
    if (firme)
    {
      for (int i = 0; i < g_unit.nfunc; ++i)
      {
        const Func* f = &g_unit.func[i];
        printf("%s %s(", vc_type_name(f->ret), f->name);
        for (int k = 0; k < f->nparams; ++k)
          printf("%s%s", k ? ", " : "", vc_type_name(f->vars[k].type));
        printf("%s)\n", f->nparams ? "" : "void");
      }
      return 0;
    }
    if (vc_lower(&g_unit, &g_ir)) return 1;
  }
  if (vc_verify(&g_ir)) return 1;
  if (check) return 0;
  if (casi) return vc_esegui(&g_ir, casi, traccia) ? 1 : 0;

  if (ir_out)
  {
    FILE* f = fopen(ir_out, "w");
    if (!f) { fprintf(stderr, "vc: non riesco a scrivere %s\n", ir_out); return 1; }
    vc_print_ir(&g_ir, in, f);
    if (fclose(f)) { fprintf(stderr, "vc: errore scrivendo %s\n", ir_out); return 1; }
  }

  if (vc_forall_ciclo(&g_ir, &g_ciclo) || vc_verify(&g_ciclo)) return 1;
  FILE* f = fopen(out, "w");
  if (!f) { fprintf(stderr, "vc: non riesco a scrivere %s\n", out); return 1; }
  int rc = vc_backend(&g_ciclo, in, f);
  if (fclose(f)) { fprintf(stderr, "vc: errore scrivendo %s\n", out); rc = -1; }
  if (rc) { remove(out); return 1; }
  return 0;
}
