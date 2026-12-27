#ifndef VC_H
#define VC_H

#include <stdint.h>
#include <stdio.h>

// ---------------------------------------------------------------------------
//  vc.h — VC, IL COMPILATORE DELLA CPU SCALARE (27/12/2026, §3.126).
//
//  Il perche' e le regole stanno in docs/proposta-vc.md. Qui le strutture che
//  passano da una fase all'altra, un file per fase (la sezione 8):
//
//      lex.c      il testo      -> i token
//      parse.c    i token       -> l'albero (Unit)
//      lower.c    l'albero      -> l'IR (IrUnit), e la sua stampa
//      backend.c  l'IR          -> il .vasm. Il SOLO file che conosce i
//                                  registri della macchina
//
//  La fase dei tipi (vc --check) non ha ancora un file: nel primo passo c'e'
//  un tipo solo, uint32.
//
//  --- IL PRIMO PASSO ---
//  Funzioni foglia con 0..4 parametri uint32 e un corpo di un solo return;
//  espressioni con i parametri, costanti col suffisso u, + e -. Tutto il resto
//  e' un errore con file e riga, mai un silenzio.
//
//  Niente memoria dinamica: tabelle fisse, e un errore quando si riempiono,
//  come locator.c.
// ---------------------------------------------------------------------------

#define VC_NAME       64     // un nome, terminatore compreso
#define VC_MAX_SRC    (256 * 1024)
#define VC_MAX_LINES  8192
#define VC_MAX_TOK    16384
#define VC_MAX_EXPR   8192
#define VC_MAX_FUNC   128
#define VC_MAX_PARAM  4      // la convenzione di chiamata: r1..r4
#define VC_MAX_IR     16384

// --- gli errori (main.c) ----------------------------------------------------
// Un errore dice SEMPRE dove: "file:riga: messaggio" su stderr. vc si ferma al
// primo. Restituisce -1, cosi' si scrive `return vc_fail(...)`.
int vc_fail(int line, const char* fmt, ...);

// La riga `line` del sorgente, senza gli spazi in testa (per i commenti del
// .vasm); *len la sua lunghezza.
const char* vc_src_line(int line, int* len);

// --- 1. i token -------------------------------------------------------------
typedef enum
{
  TK_EOF,
  TK_IDENT,
  TK_NUM,
  TK_PUNCT
} TokKind;

typedef struct
{
  TokKind  kind;
  char     text[VC_NAME];   // come e' scritto; per TK_NUM anche il suffisso
  uint64_t value;           // TK_NUM
  int      has_u;           // TK_NUM: il suffisso u
  int      line;
} Tok;

typedef struct
{
  Tok tok[VC_MAX_TOK];
  int count;
} TokList;

int vc_lex(const char* src, TokList* out);

// --- 2. l'albero ------------------------------------------------------------
typedef enum
{
  EX_PARAM,
  EX_CONST,
  EX_ADD,
  EX_SUB
} ExprKind;

typedef struct Expr
{
  ExprKind     kind;
  int          line;
  int          param;       // EX_PARAM: l'indice, 0..3
  uint64_t     value;       // EX_CONST
  struct Expr* l;
  struct Expr* r;
} Expr;

typedef struct
{
  char  name[VC_NAME];
  int   line;
  int   nparams;
  char  params[VC_MAX_PARAM][VC_NAME];
  Expr* ret;                // il corpo: return ret;
} Func;

typedef struct
{
  Func func[VC_MAX_FUNC];
  int  nfunc;
  Expr pool[VC_MAX_EXPR];
  int  nexpr;
} Unit;

int vc_parse(const TokList* toks, Unit* u);

// --- 3. l'IR ----------------------------------------------------------------
//
// A tre indirizzi, su temporanei senza limite (t1, t2...), senza SSA. NON
// conosce la CPU (la sezione 8): niente registri, niente istruzioni di
// vcpu_sim. Un operando e' un temporaneo, un parametro o una costante.
typedef enum
{
  VA_TEMP,
  VA_PARAM,
  VA_CONST
} ValKind;

typedef struct
{
  ValKind  kind;
  int      n;               // VA_TEMP: il numero (da 1); VA_PARAM: l'indice
  uint64_t value;           // VA_CONST
} Val;

typedef enum
{
  IR_ADD,                   // dst = a + b, su tutto il registro
  IR_SUB,                   // dst = a - b
  IR_ZEXT32,                // dst = a riportato a 32 bit, senza segno
  IR_RET                    // ret a
} IrOpKind;

typedef struct
{
  IrOpKind op;
  int      dst;             // il temporaneo scritto, 0 se nessuno
  Val      a, b;
  int      line;            // la riga di VC da cui viene
} IrOp;

typedef struct
{
  char name[VC_NAME];
  int  nparams;
  char params[VC_MAX_PARAM][VC_NAME];
  int  first;               // le sue operazioni: op[first .. first+nops-1]
  int  nops;
  int  ntemps;              // t1..tntemps
} IrFunc;

typedef struct
{
  IrFunc func[VC_MAX_FUNC];
  int    nfunc;
  IrOp   op[VC_MAX_IR];
  int    nops;
} IrUnit;

int  vc_lower(const Unit* u, IrUnit* ir);
void vc_print_ir(const IrUnit* ir, const char* origin, FILE* out);

// --- 4. il backend ----------------------------------------------------------
int vc_backend(const IrUnit* ir, const char* origin, FILE* out);

#endif
