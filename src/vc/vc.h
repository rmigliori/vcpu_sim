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
//      types.c    l'albero      -> l'albero coi tipi; vc --check si ferma qui
//      lower.c    l'albero      -> l'IR (IrUnit), e la sua stampa
//      backend.c  l'IR          -> il .vasm. Il SOLO file che conosce i
//                                  registri della macchina
//
//  --- COSA C'E' ---
//  Il primo passo (§3.126): funzioni foglia, parametri uint32, return,
//  costanti col suffisso u, + e -. Il secondo (§3.127): il corpo di una
//  funzione -- le locali, l'assegnamento, if/else, while, il return
//  anticipato, i confronti, && || ! e boolean. Il terzo (§3.128): sint32, le
//  costanti con segno, il meno, (uint32) e (sint32), i confronti con segno.
//  Il quinto (§3.130): le chiamate -- le dichiarazioni, void, (void)f(x), il
//  frame sullo stack. Tutto il resto e' un errore con file e riga, mai un
//  silenzio.
//
//  Niente memoria dinamica: tabelle fisse, e un errore quando si riempiono,
//  come locator.c.
// ---------------------------------------------------------------------------

#define VC_NAME       64     // un nome, terminatore compreso
#define VC_MAX_SRC    (256 * 1024)
#define VC_MAX_LINES  8192
#define VC_MAX_TOK    16384
#define VC_MAX_EXPR   8192
#define VC_MAX_STMT   8192
#define VC_MAX_FUNC   128
#define VC_MAX_PARAM  4      // la convenzione di chiamata: r1..r4
#define VC_MAX_VARS   64     // per funzione, parametri compresi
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
  TY_UINT32,
  TY_SINT32,
  TY_BOOL,
  TY_VOID                   // solo come tipo restituito da una funzione
} Type;

typedef enum
{
  EX_VAR,
  EX_CONST,                 // un numero (1 sint32, 1u uint32), TRUE, FALSE
  EX_ADD, EX_SUB,
  EX_EQ, EX_NE, EX_LT, EX_LE, EX_GT, EX_GE,
  EX_AND, EX_OR, EX_NOT,
  EX_NEG,                   // -l
  EX_CAST,                  // (type)l
  EX_CALL                   // callee(args...)
} ExprKind;

typedef struct Expr
{
  ExprKind     kind;
  int          line;
  Type         type;        // EX_CONST, EX_CAST: dal parser; il resto: da types.c
  int          var;         // EX_VAR: l'indice in Func.vars
  uint64_t     value;       // EX_CONST
  struct Expr* l;
  struct Expr* r;           // EX_NOT, EX_NEG, EX_CAST: solo l
  int          callee;      // EX_CALL: l'indice in Unit.func
  int          nargs;
  struct Expr* args[VC_MAX_PARAM];
} Expr;

typedef enum
{
  ST_DECL,                  // vars[var] = e, la nascita di una locale
  ST_ASSIGN,                // vars[var] = e
  ST_IF,                    // if (e) body else els
  ST_WHILE,                 // while (e) body
  ST_RETURN,                // return e; e NULL in una funzione void
  ST_CALL                   // e, una chiamata da sola; (void)e se discard
} StmtKind;

typedef struct Stmt
{
  StmtKind     kind;
  int          line;
  int          var;
  int          discard;     // ST_CALL: scritta (void)f(...)
  Expr*        e;
  struct Stmt* body;
  struct Stmt* els;         // ST_IF: NULL se non c'e' else
  struct Stmt* next;        // l'istruzione dopo, nello stesso blocco
} Stmt;

// I parametri sono le prime nparams variabili; le locali seguono, nell'ordine
// in cui nascono. Due locali in blocchi fratelli possono avere lo stesso nome:
// sono due variabili.
typedef struct
{
  char name[VC_NAME];
  Type type;
  int  line;
} Var;

// Una funzione dichiarata e non definita nel file e' esterna: in VC o in
// assembly altrove, e il .vasm la nomina con .extern.
typedef struct
{
  char  name[VC_NAME];
  int   line;               // la definizione, o la prima dichiarazione
  int   decl_line;          // la prima volta che il nome compare
  int   end_line;           // la riga della '}' finale
  int   has_body;
  Type  ret;
  int   nparams;
  Var   vars[VC_MAX_VARS];
  int   nvars;
  Stmt* body;
} Func;

typedef struct
{
  Func func[VC_MAX_FUNC];
  int  nfunc;
  Expr pool[VC_MAX_EXPR];
  int  nexpr;
  Stmt stmts[VC_MAX_STMT];
  int  nstmt;
} Unit;

int vc_parse(const TokList* toks, Unit* u);

// --- 3. i tipi --------------------------------------------------------------
int         vc_types(Unit* u);
const char* vc_type_name(Type t);     // "uint32", "sint32", "boolean", "void"

// --- 4. l'IR ----------------------------------------------------------------
//
// A tre indirizzi, su temporanei senza limite (t1, t2...), senza SSA. NON
// conosce la CPU (la sezione 8): niente registri, niente istruzioni di
// vcpu_sim. Un operando e' un temporaneo, una variabile o una costante.
//
// I temporanei vivono dentro UNA istruzione di VC: non attraversano mai il
// salto all'indietro di un while, ne' una chiamata (una chiamata per
// istruzione, §3.130). Le variabili si', e il backend da' a ognuna una casa
// fissa: un registro o una cella del frame.
typedef enum
{
  VA_TEMP,
  VA_VAR,
  VA_CONST
} ValKind;

typedef struct
{
  ValKind  kind;
  int      n;               // VA_TEMP: il numero (da 1); VA_VAR: l'indice
  uint64_t value;           // VA_CONST
} Val;

// I confronti dell'IR dicono il segno: e' una regola del C, non della CPU.
typedef enum
{
  CMP_EQ, CMP_NE,
  CMP_ULT, CMP_ULE, CMP_UGT, CMP_UGE,
  CMP_SLT, CMP_SLE, CMP_SGT, CMP_SGE
} Cmp;

typedef enum
{
  IR_ADD,                   // d = a + b, su tutto il registro
  IR_SUB,                   // d = a - b
  IR_ZEXT32,                // d = a riportato a 32 bit, senza segno
  IR_SEXT32,                // d = a riportato a 32 bit, col segno
  IR_SET,                   // d = (a cmp b), 0 o 1
  IR_MOV,                   // d = a
  IR_LABEL,                 // Llabel:
  IR_JMP,                   // goto Llabel
  IR_BR,                    // if (a cmp b) goto Llabel
  IR_CALL,                  // d = callee(args...); d nessuno se void o scartato
  IR_RET,                   // ret a
  IR_RET_VOID               // ret
} IrOpKind;

typedef struct
{
  IrOpKind op;
  Val      d;               // la destinazione: un temporaneo o una variabile
  Val      a, b;
  Cmp      cmp;             // IR_SET, IR_BR
  int      label;           // IR_LABEL, IR_JMP, IR_BR
  int      callee;          // IR_CALL: l'indice in IrUnit.fname
  int      nargs;
  Val      args[VC_MAX_PARAM];
  int      line;            // la riga di VC da cui viene
} IrOp;

typedef struct
{
  char name[VC_NAME];
  int  nparams;
  Var  vars[VC_MAX_VARS];
  int  nvars;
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
  int    nlabels;           // L1..Lnlabels, unici nel file
  char   fname[VC_MAX_FUNC][VC_NAME];   // le funzioni di Unit, nello stesso
  int    fbody[VC_MAX_FUNC];            // ordine: chi chiama le nomina cosi'
  int    nfname;
} IrUnit;

int  vc_lower(const Unit* u, IrUnit* ir);
void vc_print_ir(const IrUnit* ir, const char* origin, FILE* out);

// --- 5. il backend ----------------------------------------------------------
int vc_backend(const IrUnit* ir, const char* origin, FILE* out);

#endif
