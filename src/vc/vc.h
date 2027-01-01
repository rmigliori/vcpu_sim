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
//      leggi.c    il testo .ir  -> l'IR: vc x.ir, al posto delle prime tre
//      verifica.c l'IR          -> giusto o un errore interno, sempre
//      esegui.c   l'IR e i casi -> i risultati: vc --esegui-ir, l'interprete
//      passi.c    l'IR          -> un altro IR: il passo forall -> ciclo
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
//  frame sullo stack. Il sesto (§3.131): le strutture e i puntatori, NULL,
//  -> . & *, il cast al primo campo, le globali. Il settimo (§3.133): gli
//  array globali, a[i], il for, x++ e x--, < fra puntatori. Il 7b, primo
//  commit (§3.138): l'IR esatto, coi tipi sui valori e wrap; secondo
//  (§3.139): il verificatore e l'interprete; terzo, 3a (§3.140): il lettore
//  dell'IR; 3b (§3.141-§3.142): la traccia leggibile e il forall. Tutto il
//  resto e' un errore con
//  file e riga, mai un silenzio.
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
#define VC_MAX_STATIC 32     // le static di una funzione (§3.147)
#define VC_MAX_IR     16384
#define VC_MAX_TYPES  256    // i tipi: i quattro di base, i puntatori, le strutture
#define VC_MAX_STRUCT 64
#define VC_MAX_FIELDS 32     // per struttura
#define VC_MAX_GLOBAL 256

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

// UN TIPO E' UN INDICE nella tabella Unit.types (§3.131). I primi cinque sono
// fissi; un puntatore o una struttura ne prende uno nuovo, e lo stesso
// puntatore lo stesso indice (vc_ptr_to): due tipi sono uguali se sono lo
// stesso numero.
typedef int Type;
enum
{
  TY_UINT32,
  TY_SINT32,
  TY_BOOL,
  TY_VOID,                  // solo come tipo restituito da una funzione
  TY_NULL,                  // il tipo di NULL: va con ogni puntatore
  TY_FIRST                  // il primo indice libero
};

typedef enum
{
  TC_BASE,
  TC_PTR,                   // un puntatore a `to`
  TC_STRUCT,                // la struttura Unit.st[st]
  TC_ARRAY                  // n elementi di tipo `to` (§3.133)
} TypeClass;

typedef struct
{
  TypeClass cls;
  Type      to;
  int       st;
  int       n;
} TypeInfo;

// Una struttura: typedef struct T { ... } T; (§3.131). `struct T` prima della
// definizione la crea incompleta: un puntatore a lei si puo' gia' scrivere.
typedef struct
{
  char name[VC_NAME];
  Type type;
  int  off;                 // in byte dall'inizio della struttura
  int  line;
} Field;

typedef struct
{
  char  name[VC_NAME];
  Type  type;
  int   line;
  int   complete;           // i campi sono letti: si puo' usare per valore
  int   typedefd;           // il nome T da solo e' un tipo
  int   block;              // dichiarata in un corpo (§3.148): vale nel blocco
  int   hidden;             // il suo blocco e' chiuso: il nome non si vede
  int   nfields;
  Field field[VC_MAX_FIELDS];
  int   size;
} Struct;

// Una globale: definita qui (parte a zero), o extern (in un altro file, anche
// in assembly). static: non si esporta.
typedef struct
{
  char name[VC_NAME];
  Type type;
  int  line;
  int  is_static;
  int  defined;
} Global;

typedef enum
{
  EX_VAR,
  EX_GLOBAL,                // var e' l'indice in Unit.glob
  EX_CONST,                 // un numero (1 sint32, 1u uint32), TRUE, FALSE
  EX_NULL,
  EX_ADD, EX_SUB,
  EX_EQ, EX_NE, EX_LT, EX_LE, EX_GT, EX_GE,
  EX_AND, EX_OR, EX_NOT,
  EX_NEG,                   // -l
  EX_CAST,                  // (type)l
  EX_CALL,                  // callee(args...)
  EX_MEMBER,                // l.name, o l->name se arrow
  EX_DEREF,                 // *l
  EX_ADDR,                  // &l
  EX_INDEX                  // l[r]: l e' un array
} ExprKind;

typedef struct Expr
{
  ExprKind     kind;
  int          line;
  Type         type;        // EX_CONST, EX_CAST: dal parser; il resto: da types.c
  int          var;         // EX_VAR: l'indice in Func.vars; EX_GLOBAL in Unit.glob
  uint64_t     value;       // EX_CONST
  struct Expr* l;
  struct Expr* r;           // EX_NOT, EX_NEG, EX_CAST, EX_MEMBER...: solo l
  int          callee;      // EX_CALL: l'indice in Unit.func
  int          nargs;
  struct Expr* args[VC_MAX_PARAM];
  char         name[VC_NAME];   // EX_MEMBER: il campo
  int          arrow;           // EX_MEMBER: scritto ->
  int          off;             // EX_MEMBER: l'offset del campo, da types.c
  int          decay;           // EX_GLOBAL: un array usato come valore vale
                                // &a[0] (types.c), e type e' gia' il puntatore
} Expr;

typedef enum
{
  ST_DECL,                  // vars[var] = e, la nascita di una locale
  ST_ASSIGN,                // lhs = e: una locale, una globale, un campo, *p
  ST_IF,                    // if (e) body else els
  ST_WHILE,                 // while (e) body
  ST_RETURN,                // return e; e NULL in una funzione void
  ST_CALL,                  // e, una chiamata da sola; (void)e se discard
  ST_INCR,                  // lhs++ (delta 1) o lhs-- (delta -1)
  ST_FOR,                   // for (init; e; step) body
  ST_USE                    // (void)p: il parametro var e' inutilizzato apposta
                            // (MISRA 2.7, §3.148); nessun codice
} StmtKind;

typedef struct Stmt
{
  StmtKind     kind;
  int          line;
  int          var;
  int          discard;     // ST_CALL: scritta (void)f(...)
  int          zero;        // ST_DECL: = { 0 } (§3.148), e e' NULL
  Expr*        lhs;         // ST_ASSIGN, ST_INCR
  int          delta;       // ST_INCR
  Expr*        e;
  struct Stmt* init;        // ST_FOR
  struct Stmt* step;        // ST_FOR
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
  Func     func[VC_MAX_FUNC];
  int      nfunc;
  Expr     pool[VC_MAX_EXPR];
  int      nexpr;
  Stmt     stmts[VC_MAX_STMT];
  int      nstmt;
  TypeInfo types[VC_MAX_TYPES];
  int      ntypes;
  Struct   st[VC_MAX_STRUCT];
  int      nst;
  Global   glob[VC_MAX_GLOBAL];
  int      nglob;
} Unit;

int vc_parse(const TokList* toks, Unit* u);

// --- 3. i tipi --------------------------------------------------------------
int  vc_types(Unit* u);

// La tabella dei tipi di u: vc_parse la apre con i tipi fissi, e da li' in
// poi le funzioni qui sotto la leggono e la riempiono.
void vc_types_begin(Unit* u);
Type vc_ptr_to(Type t, int line);     // -1 se la tabella e' piena
Type vc_struct_type(int st, int line);
Type vc_array_of(Type t, int n, int line);
int  vc_is_ptr(Type t);
int  vc_is_struct(Type t);
int  vc_is_array(Type t);
int  vc_array_len(Type t);
Type vc_pointee(Type t);              // anche l'elemento di un array
int  vc_size_of(Type t);              // in byte, in memoria
const Struct* vc_struct_of(Type t);   // NULL se t non e' una struttura

// "uint32", "boolean", "void", "NULL", "LINK", "LINK*", "TCB**" (la forma
// di VC, §3.132: il puntatore fa parte del tipo). Il testo
// vive fino a qualche chiamata dopo: basta per un messaggio.
const char* vc_type_name(Type t);

// --- 4. l'IR ----------------------------------------------------------------
//
// A tre indirizzi, su temporanei senza limite (t1, t2...), senza SSA. NON
// conosce la CPU (la sezione 8): niente registri, niente istruzioni di
// vcpu_sim. Un operando e' un temporaneo, una variabile o una costante.
//
// L'IR ESATTO (deciso il 29/12, §3.135-§3.136; il codice §3.138). Un valore
// e' un numero intero con un tipo, non una sequenza di bit: un s32 puo'
// valere -1. Un'istruzione aritmetica da' il risultato esatto -- add e sub
// di due tipi a n bit stanno in n+1 bit, mul in 2n -- e la riduzione del C
// e' un'istruzione a parte, wrap.u32 o wrap.s32. Il segno di un confronto,
// di una load, di un wrap viene dal tipo; il backend sceglie le istruzioni
// della macchina da li'.
typedef enum
{
  IK_NONE,                  // nessun valore: void, una store, un salto
  IK_U,                     // un intero senza segno a `bits` bit
  IK_S,                     // un intero con segno a `bits` bit
  IK_PTR,                   // un indirizzo, senza segno
  IK_BOOL                   // 0 o 1
} IrKind;

typedef struct
{
  IrKind kind;
  int    bits;              // IK_U, IK_S: da 1 a 64 (oggi 32, 33, 64)
} IrType;

// I tipi dell'IR scritti: u32, s33, ptr, bool. Il testo vive fino a qualche
// chiamata dopo, come vc_type_name.
const char* vc_ir_type_name(IrType t);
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

// I confronti dell'IR non dicono il segno: si confrontano due numeri dello
// stesso tipo, e il segno e' del tipo (IrOp.cty).
typedef enum
{
  CMP_EQ, CMP_NE, CMP_LT, CMP_LE, CMP_GT, CMP_GE
} Cmp;

typedef enum
{
  IR_ADD,                   // d = a + b esatto; con a ptr, d e' ptr
  IR_SUB,                   // d = a - b esatto
  IR_MUL,                   // d = a * b esatto: solo per scalare un indice (§3.133)
  IR_WRAP,                  // d = wrap.T a: a modulo 2^32, nell'intervallo di T
  IR_SET,                   // d = set a cmp b: 1 se vale, 0 se no
  IR_MOV,                   // d = a
  IR_LABEL,                 // Llabel:
  IR_JMP,                   // goto Llabel
  IR_BR,                    // if a cmp b goto Llabel
  IR_CALL,                  // d = call callee(args...); d nessuno se void o scartato
  IR_RET,                   // ret a
  IR_RET_VOID,              // ret
  IR_ADDR,                  // d = addr g: l'indirizzo della globale sym
  IR_LOAD,                  // d = load.T [a + off]
  IR_STORE,                 // store.T [a + off], b
  IR_FORALL,                // forall d: T in [a, b): d e' l'indice, che dichiara
  IR_ENDFORALL,             // endforall
  IR_ADDRLOCAL,             // d = addrlocal m: l'indirizzo della locale sym
  IR_COPY,                  // copy [a], [b], n: n byte da b ad a
  IR_ZERO                   // zero [a], n: n byte a zero da a (§3.148)
} IrOpKind;

// LE LOCALI IN MEMORIA (§3.145, il passo 8a; docs/proposta-vc.md, 4.9 e
// sezione 8). "local m: 8 byte" in testa alla funzione: memoria con un
// indirizzo, senza tipo, come una globale; si legge e si scrive con load e
// store, passando da addrlocal. Una var e' un valore, senza indirizzo. Nel
// C: una locale struttura, e una locale (anche un parametro) di cui si
// prende l'indirizzo. copy copia un multiplo di 4 byte; due blocchi che si
// sovrappongono in parte non sono ammessi, come in C. zero [a], n e' { 0 }
// (§3.148): tutto l'oggetto a zero, come vuole il C11 (6.7.9), anche il
// riempimento quando ci sara'. Un parametro in memoria
// (§3.146) si scrive "local n: u32" nella firma: e' una locale di 4 byte che
// nasce col valore dell'argomento, e come valore non si legge (IrFunc.vloc).
#define VC_MAX_LOCALS 16    // per funzione

// IL FORALL (§3.142; docs/proposta-vc.md, sezione 8). Le righe fra forall ed
// endforall sono il corpo, eseguito per ogni valore dell'indice da a a b - 1:
// e' un ciclo PIU' IL PERMESSO di eseguire i giri in qualunque ordine, anche
// tutti insieme. Gli estremi sono variabili o costanti del tipo dell'indice,
// letti una volta. L'indice e le var scritte in testa al corpo sono
// VARIABILI DEL GIRO (§3.143): ogni giro ha le sue, e dopo l'endforall non
// esistono (IrFunc.vscope). Se il programma vuole l'indice dopo il ciclo,
// chi scrive il forall scrive dopo l'endforall il valore che gli da' il C. Le
// regole della regione sono del verificatore, il controllo degli accessi
// dell'interprete; il backend non lo vede: prima c'e' il passo forall ->
// ciclo. Un forall sta in un altro fino a VC_FORALL_LIVELLI.
#define VC_FORALL_LIVELLI 4

// LA MEMORIA (§3.131). Un puntatore misura VC_PTR_SIZE byte (docs/proposta-
// vc.md, sezione 3): e' un parametro dell'abbassamento, non della CPU. La
// stessa misura e' nella riga "memoria:" in testa all'IR.
#define VC_PTR_SIZE 4

typedef struct
{
  IrOpKind op;
  Val      d;               // la destinazione: un temporaneo o una variabile
  Val      a, b;
  IrType   ty;              // il tipo del risultato; IR_WRAP quello in cui si
                            // riporta, IR_LOAD e IR_STORE quello letto o scritto
  IrType   cty;             // IR_SET, IR_BR: il tipo dei due operandi
  Cmp      cmp;             // IR_SET, IR_BR
  int      label;           // IR_LABEL, IR_JMP, IR_BR
  int      callee;          // IR_CALL: l'indice in IrUnit.fname
  int      nargs;
  Val      args[VC_MAX_PARAM];
  int      sym;             // IR_ADDR: l'indice in IrUnit.gname; IR_ADDRLOCAL
                            // in IrFunc.lname
  int      off;             // IR_LOAD, IR_STORE: in byte; IR_COPY, IR_ZERO: i byte
  int      line;            // la riga di VC da cui viene
} IrOp;

typedef struct
{
  char   name[VC_NAME];
  int    nparams;
  Var    vars[VC_MAX_VARS];
  IrType vty[VC_MAX_VARS];  // il tipo di ogni variabile, nell'IR
  int    vscope[VC_MAX_VARS];   // 0: della funzione; k + 1: del giro del forall
                                // alla riga k della funzione (op[first + k])
  IrType ret;               // IK_NONE se void
  int    nvars;
  int    vloc[VC_MAX_VARS]; // 0: un valore; k + 1: vive nella locale k, e si
                            // legge e si scrive solo con addrlocal (§3.146)
  char   lname[VC_MAX_LOCALS][VC_NAME];   // le locali in memoria
  int    lsize[VC_MAX_LOCALS];            // in byte, un multiplo di 4
  int    nlocals;
  int    first;             // le sue operazioni: op[first .. first+nops-1]
  int    nops;
  int    ntemps;            // t1..tntemps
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
  int    ffunc[VC_MAX_FUNC];            // l'indice in func, -1 se esterna
  IrType fret[VC_MAX_FUNC];             // la firma, anche delle esterne: la
  IrType fpar[VC_MAX_FUNC][VC_MAX_PARAM];   // controlla il verificatore
  int    fnpar[VC_MAX_FUNC];
  int    nfname;
  char   gname[VC_MAX_GLOBAL][VC_NAME]; // le globali di Unit, nello stesso
  int    gsize[VC_MAX_GLOBAL];          // ordine: in byte
  int    gdefined[VC_MAX_GLOBAL];       // 0: extern, e' altrove
  int    gstatic[VC_MAX_GLOBAL];
  int    nglob;
} IrUnit;

int  vc_lower(const Unit* u, IrUnit* ir);
void vc_print_ir(const IrUnit* ir, const char* origin, FILE* out);

// Un'istruzione dell'IR com'e' scritta da vc_print_ir, senza il commento col
// tipo: per la traccia dell'interprete.
void vc_ir_op_text(const IrUnit* ir, const IrFunc* f, const IrOp* o, char* out, int n);

// Un tipo intero dell'IR contiene il numero v? Una costante, un valore
// dell'interprete. ptr: un indirizzo a VC_PTR_SIZE byte.
int vc_ir_fits(IrType t, __int128 v);

// --- 4a. il lettore (§3.140) ------------------------------------------------
// vc x.ir: il testo che vc_print_ir scrive, riletto in un IrUnit come quello
// dell'abbassamento. Controlla la forma; il resto lo dice il verificatore.
// src e' il file intero; IrOp.line e' la riga del .ir.
int vc_read_ir(const char* src, IrUnit* ir);

// --- 4b. il verificatore (§3.139) -------------------------------------------
// Sempre acceso dopo l'abbassamento: i tipi, i temporanei, le etichette
// (docs/proposta-vc.md, sezione 8). Un IR malformato e' un errore di vc, e
// si ferma con "file:riga: verificatore: ...".
int vc_verify(const IrUnit* ir);

// --- 4c. l'interprete (§3.139) ----------------------------------------------
// vc --esegui-ir: esegue l'IR sui casi di un file .casi, senza backend ne'
// vcpu_sim, e scrive un numero per caso. traccia: NULL, o il file della
// traccia.
int vc_esegui(const IrUnit* ir, const char* casi, const char* traccia);

// --- 4d. i passi (§3.142) ---------------------------------------------------
// Fra l'abbassamento (o il lettore) e il backend: prendono un IR e ne danno
// un altro, e dopo ognuno il verificatore. Il primo, forall -> ciclo, fa di
// ogni forall un ciclo in avanti: il backend scalare ignora il permesso.
int vc_forall_ciclo(const IrUnit* in, IrUnit* out);

// --- 5. il backend ----------------------------------------------------------
int vc_backend(const IrUnit* ir, const char* origin, FILE* out);

#endif
