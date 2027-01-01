# VC, il linguaggio della CPU scalare

> **Scritta e approvata il 27/12/2026** (§3.125). Raccoglie le decisioni
> sparse nel diario (§3.109, §3.110, §3.118, §3.119) e aggiunge una cosa
> nuova: il **confine** (sezione 4), cioè l'elenco di ciò che il kernel usa
> davvero, letto nel codice di `rtos/` e `generic/`.
>
> Ogni voce dice da dove viene: un paragrafo del diario, oppure
> **«deciso il 27/12»**, cioè approvata dall'utente leggendo questo
> documento. Niente qui si ridiscute senza scriverlo nel diario.
>
> Accanto a questo documento c'è `docs/proposta-linguaggio-alto-livello.md`
> (settembre 2026): un altro linguaggio, centrato sugli array. È il **seme
> del VC vettoriale** (§3.119), e qui non si usa.

**Deciso il 27/12, leggendo questo documento**, in ordine di sezione:

```
2   l'oracolo: -include dei typedef, le opzioni di gcc, i .casi
3   i puntatori a 32 bit, su ogni bersaglio di VC; l'oracolo e' gcc -m32
4   la conversione fra una struttura e il suo primo campo (le liste)
4   le costanti con #define, senza enum
4   l'aritmetica dei puntatori: solo indici e ++ su un array
4   gli inizializzatori designati, per le variabili globali
4   cinque routine dello scheduler restano in assembly, per ora
3   uint32 e sint32: le costanti, niente mescolanze, il meno, (sint32)
    modulo 2^32 (col terzo passo)
4   quattro regole del corpo di una funzione (4.5, col secondo passo)
4   cinque regole delle chiamate (4.6, col quinto passo)
4   le strutture e i puntatori (4.7, col sesto passo, 28/12)
4   una struttura non si passa e non si restituisce per valore: mai
    (4.2, 28/12)
4   MISRA 13.2 e' una regola per chi scrive, non un controllo di vc
    (4.6, 28/12)
3   i tipi stretti dopo semaphore (28/12)
3   la forma dei puntatori: T* p, l'asterisco col tipo (28/12)
4   p++ sui puntatori rimandato, non tolto (4.3c, 28/12)
4   gli array e il for (4.8, col settimo passo, 28/12)
8   un IR ricco di informazione: fatti e permessi, e decide il backend
    (l'idea dell'utente, 28/12)
9   il passo 11, l'ottimizzatore dei cicli, dopo semaphore (28/12)
8   la casa delle variabili e il frame (col quinto passo)
6   l'header C sorgente unica, vc genera i .vinc
8   il linguaggio intermedio (IR), che non conosce la CPU
8   vc scritto in C, come l'assemblatore
8   la convenzione di chiamata
8   gli adattatori .vasm fra VC e il kernel in assembly
8   un IR esatto e unico: l'aritmetica binaria esatta, wrap per la
    riduzione del C, i tipi sui valori; un IR solo per ogni CPU; la
    configurazione e' solo cio' che il programma vede; il verificatore e
    l'interprete (l'idea dell'utente, 29/12, §3.135-§3.136)
8   istruzioni e annotazioni (la prova "toglila"); le riduzioni sui
    float sono istruzioni; il forall nell'IR, senza tipo vettore; il
    compilatore a piu' passi, col riassunto mod/ref per modulo e
    l'assembly che scrive tutto; lo scopo dell'ottimizzatore, l'analisi
    delle dipendenze (l'utente, 29/12, §3.136)
9   il passo 7b prima dell'8a, in tre commit; il forall col terzo,
    insieme al lettore dell'IR; il passo 11 allargato (29/12, §3.136)
4   le locali in memoria (8a), la locale static (8b), il tipo nel
    blocco con { 0 } e MISRA 2.7 in vc con (void)p; (8c); le quattro
    regole aggiunte al 4.8 (4.9, 29/12, §3.137)
```

---

## Glossario

Le sigle e i nomi usati più avanti (aggiunto il 29/12, §3.138; si
aggiorna a ogni nome nuovo).

**I nomi dell'IR** (sezione 8):

```
u32, s32      un intero senza segno (unsigned) / con segno (signed) a 32
              bit. In generale uN e sN: N bit. u32 va da 0 a 2^32-1, s32
              da -2^31 a 2^31-1
s33, u33,     i tipi esatti dei risultati: add e sub di due tipi a n bit
u64, s64      stanno in n+1 bit, mul in 2n (sezione 8, "Perche' s33")
ptr           un indirizzo di memoria (pointer), senza segno
bool          0 o 1
wrap.u32      riporta un numero esatto nei 32 bit senza segno: modulo 2^32
wrap.s32      lo stesso, nell'intervallo con segno
load.T        legge dalla memoria un valore di tipo T; store.T lo scrive
addr g        l'indirizzo della globale g
set, if       un confronto come valore (0 o 1), o come salto
t1, t2        i temporanei: i valori intermedi senza nome. Nel testo il
              tipo e' scritto dove nascono: t1: s33 = sub x, y
L1:           un'etichetta, dove salta un goto
istruzione,   cio' che si calcola; cio' che e' vero del calcolo, e si
annotazione   puo' ignorare (sezione 8)
ciclo         nell'IR non c'e' un for: un for o un while del C diventano
              etichette e goto, e i giri vanno nell'ordine del C
forall        un ciclo coi giri indipendenti: il PERMESSO di eseguirli in
              qualunque ordine, anche insieme, perche' il risultato non
              cambia. Lo scrive solo il compilatore, quando l'ha
              dimostrato; in VC non c'e'. Il backend scalare lo ignora,
              quello vettoriale lo usa (sezione 8, "Il forall")
variabile     l'indice di un forall e le var in testa al suo corpo: ogni
del giro      giro ha le sue (su una CPU vettoriale, una corsia), e dopo
              l'endforall non esistono. Le altre variabili sono della
              funzione: una copia sola, di tutti i giri
```

**Le istruzioni della macchina** (`docs/manual.md`, le tabelle):

```
lw, lwu       load word: legge 32 bit, estesi col segno o con zeri (u)
sw, sd, ld    store word; store e load di 64 bit (il frame)
blt, bltu     branch if less than: salta se minore, con segno o senza (u);
              cosi' ble, bgt, bge, beq, bne
slt, sltu     set if less than: 1 se minore, con segno o senza
slli, srli,   shift left/right logical/arithmetic immediate: sposta i bit;
srai          l'aritmetico a destra replica il segno
li, addi      carica una costante; somma una costante
```

**Le altre sigle:**

```
IR            Intermediate Representation: il linguaggio intermedio
SSA           Static Single Assignment: ogni valore assegnato una volta
MISRA         le regole del C per il software di sicurezza (Motor
              Industry Software Reliability Association)
UBSan         Undefined Behavior Sanitizer di gcc: ferma il programma su
              un comportamento indefinito del C
mod/ref       il riassunto di cio' che una funzione modifica e legge
VL, VLMAX     quanti elementi fa un'istruzione vettoriale; il massimo
MAC, FMA      multiply-accumulate; fused multiply-add (un solo
              arrotondamento)
```

---

## 1. Lo scopo

`vcpu_sim` è un **progetto di studio** (§3.109). L'ordine dei lavori:

```
1  lo scheduler in assembly                      FATTO (§3.108)
2  VC, un sottoinsieme del C                     questo documento
3  lo scheduler in C sulla Raspberry Pi Pico 2 W (RP2350)
4  forse: una FPGA con un SoC in VHDL
```

**VC è il linguaggio della CPU scalare** (§3.119). L'architettura
dell'utente ha due CPU, e ognuna ha il suo linguaggio:

```
CPU scalare      VC, sottoinsieme del C        questo documento
CPU vettoriale   un VC suo, NON C, senza       docs/proposta-linguaggio-
                 scheduler (come il VSPA)      alto-livello.md, il seme
```

Fra le due CPU c'è il SoC (DMA, mailbox hardware, interrupt), descritto in
`docs/interfaccia-cpu-soc.md`.

---

## 2. Il senso unico

**Deciso (§3.109).** VC non è un linguaggio «stile C»: è **C vero con meno
cose**. Tutto ciò che VC accetta è C valido, con lo stesso significato. Il
contrario no: molto C non è VC.

Perché:
1. **un oracolo**: `gcc` sullo stesso sorgente deve dare lo stesso
   risultato (il *differential testing*);
2. la semantica è già decisa dal C: VC vieta, non ridecide;
3. il «C embedded» esiste già: è **MISRA C**;
4. lo stesso sorgente gira sotto Linux, quasi gratis;
5. gli strumenti ci sono già (`gcc -Wall`, `cppcheck`);
6. ciò che si impara si porta al lavoro.

```
un sorgente, tre compilatori:
  semaphore.c ─┬─ vc (nostro)   → .vasm → asm → .vo → ld → .vx → vcpu_sim
  (VC)         ├─ arm-none-eabi-gcc → .elf → la Pico
               └─ gcc → un eseguibile Linux
```

**`gcc` come oracolo** si compila con:
- `-fwrapv`: un `sint32` che trabocca gira modulo 2³², come in VC (§3.118,
  punto 16);
- `-funsigned-char`: `char` senza segno, come in VC (§3.109).

**Deciso il 27/12, col quarto passo di `vc` (§3.129): l'oracolo c'è.**

```
i tipi          src/vc/gcc/vc_tipi.h (i typedef, TRUE, FALSE), passato da
                gcc -include: il sorgente VC non lo nomina. Uno per
                bersaglio: questo e' per gcc -m32 sotto Linux
le opzioni      -m32 -std=c11 -O2 -fwrapv -funsigned-char
                -Wall -Wextra -Werror
i casi          tests/vc/<nome>.casi, una chiamata per riga con argomenti
                costanti del tipo del parametro; tools/oracolo.py ne fa un
                main in C e un chiamante .vasm, e ctest confronta i numeri
                (oracolo_<nome>)
```

`-O2` fa emergere un comportamento indefinito, se ce ne fosse; `-Werror`
perché un sorgente VC dev'essere C pulito. Senza `-m32` (il pacchetto
`gcc-multilib`) i test dell'oracolo restano in `ctest`, disabilitati.

**Il guardiano: `vc --check`** controlla solo sintassi e tipi. Gira su
**ogni** build e **ogni** bersaglio, prima del compilatore del bersaglio: un
costrutto non VC ferma anche la build per Linux.

**Due liste di sorgenti** (§3.109):

```
PORTABILI        il kernel, i servizi, l'applicazione: in VC.
                 vc --check li controlla
DELLA MACCHINA   l'HAL, i driver: C intero o assembly.
                 vc non li vede
```

---

## 3. I tipi

**Deciso (§3.109): i nomi di AUTOSAR**, e solo quelli.

```
interi     uint8  uint16  uint32  uint64
           sint8  sint16  sint32  sint64
float      float32
altri      boolean  char
```

`int`, `long`, `short`, `unsigned`, `signed`, `int32_t` sono **rifiutati
per nome**. Per `gcc` c'è un header di `typedef`, uno per bersaglio, nella
lista della macchina.

**`char` e `boolean` sono due tipi distinti (§3.118, punto 13).** In
memoria tutti e due sono un byte senza segno, come `uint8`.

```
char      i caratteri; "abc" e' char[]. Niente aritmetica (c + 1 rifiutato),
          i confronti si' (c >= '0' && c <= '9'); verso uint8 solo col
          cast esplicito, (uint8)c
boolean   typedef uint8 boolean (AUTOSAR), non _Bool. Ci vanno solo
          confronti, && || !, TRUE e FALSE: boolean ok = 5; e' rifiutato.
          Le condizioni di if e while devono essere boolean: if (n) e'
          rifiutato, si scrive if (n != 0u)
```

Il `boolean` **in memoria** (una globale, un campo, `&b`, una `static`) non
c'è ancora: è un byte, e aspetta coi tipi stretti dopo `semaphore` (fine
della sezione 3, deciso il 28/12). In un registro c'è: locali, parametri,
valori restituiti. Rimando scritto il 1° gennaio 2027 (§3.147), quando l'8b
l'ha fatto ritrovare.

**Niente `double` (§3.118, punto 14).** La macchina ha solo float a 32
bit, e la Pico pure. Ma il C calcola in `double` anche senza dirlo, e
l'oracolo vedrebbe una differenza. `vc --check` rifiuta:

```
i tipi          float64, double, long double
le costanti     senza suffisso f: 1.5 e' rifiutato, si scrive 1.5f
le funzioni     quelle double di math.h (sqrt, fabs...): si usano sqrtf, fabsf
```

**Le promozioni intere come il C (§3.118, punto 16).** I tipi stretti
(`uint8`, `sint16`...) salgono a 32 bit prima di ogni operazione, e un
conto a 32 bit si riporta a 32 bit dopo ogni operazione. Il costo è di due
shift; le istruzioni apposta (`addw`, `mulw`... di RV64) si fanno solo dopo
una misura.

```
uint8 a = 200, b = 100;  a + b > 255u    vero (300), come in C
uint32 x = 0xFFFFFFFFu;  x + 1u          0, come in C (nel registro: 2^32)
```

### Deciso il 28/12: la forma, `T* p`

In VC un puntatore si scrive **con l'asterisco attaccato al tipo**:
`LINK* n`, `(TCB*)n`, `LINK** pp`, `struct PCB* pcb`. «Puntatore a `LINK`»
è un tipo, come in Pascal (`n: ^Link`), e come lo tratta il C stesso nei
cast, nei tipi restituiti e nei `typedef`; in `vc` ha un indice suo nella
tabella dei tipi. La forma del C classico, `LINK *n`, viene da un'idea di
Ritchie (la dichiarazione imita l'uso: `*n` è un `LINK`) e protegge da una
trappola, `LINK* a, b;` dove `b` non è un puntatore. In VC la trappola non
c'è: un nome per dichiarazione. `vc` accetta tutte e due le scritture,
perché sono lo stesso C; la forma dei sorgenti, dei documenti e dei
messaggi di `vc` è `T* p`.

### Deciso il 27/12: i puntatori a 32 bit

Un puntatore in VC occupa **4 byte**, su ogni bersaglio di VC.

- Il kernel di oggi lo fa già: nei nodi delle liste, `fwd` sta a +0 e `bwd`
  a +4 (`queue.vinc`), e tutti i puntatori si leggono con `lw`.
- La memoria di `vcpu_sim` sta sotto 4 MiB
  (`docs/interfaccia-cpu-soc.md`, §6).
- La Pico è a 32 bit (M33 e Hazard3).

Una conseguenza per l'oracolo: `gcc` su x86-64 ha puntatori a 8 byte. Le
strutture con un puntatore dentro hanno allora un'altra disposizione, e un
programma che stampa un `sizeof` darebbe un altro numero.

**L'oracolo è `gcc -m32`**, con le stesse misure di VC: vede la stessa
macchina della Pico. Serve il pacchetto `gcc-multilib`, e l'installazione
la fa l'utente: sul VPS oggi `-m32` non linka. Si installa quando
l'oracolo comincia a servire. (L'altra strada, scartata: `vc --check` che
vieta `sizeof` sui tipi con puntatori.)

### Deciso il 27/12, col terzo passo di `vc`: uint32 e sint32

Il C converte in silenzio un `int` in `unsigned` quando li si mescola: `-1 <
1u` è falso, perché −1 diventa 4294967295. MISRA lo chiude con i «tipi
essenziali» (regole 10.x); VC prende le regole che servono ai due tipi a 32
bit (§3.128):

```
le costanti        1 e' sint32 (un int del C, a 32 bit) e deve starci;
                   1u e' uint32. 0x80000000 senza u e' rifiutato   MISRA 7.2
niente mescolanze  i due operandi di + - e dei confronti, e un valore
                   e la variabile (o il return) che lo riceve, hanno
                   lo stesso tipo: uint32 u = 0; e' rifiutato      MISRA 10.4, 10.3
le conversioni     (uint32)s e (sint32)u, e solo fra questi due:
                   un boolean resta fuori
il meno            solo su sint32: -u e' rifiutato                 MISRA 10.1
(sint32)u          oltre 0x7FFFFFFF da' il valore modulo 2^32:
                   (sint32)0xFFFFFFFFu e' -1. Il C lo lascia
                   all'implementazione (6.3.1.3); e' quello di gcc
```

Nel registro a 64 bit un `uint32` sta esteso con zeri e un `sint32` esteso
col segno: è il patto con chi chiama, anche per il valore restituito.

I tipi stretti (`uint8`, `sint16`...), dove il C promuove davvero
(`uint8 + uint8` è un `int`), dovevano venire con le strutture. **Spostati
dopo `semaphore` (28/12, §3.131):** il kernel non ha un solo accesso a byte o
a 16 bit (sezione 4), e l'assemblatore riserva la memoria solo a parole
(`.space` conta parole; mancano `.byte` e `.align`). Con loro aspetta il
`boolean` in memoria, che è un byte.

---

## 4. Il confine: cosa entra in VC

**Deciso (§3.109): entra solo ciò che serve al kernel.** Il confine si
scrive prima, contro la deriva verso il C intero.

**Come è fatto l'elenco.** Ho letto, il 27/12/2026, il codice del kernel
sul ramo `scalare`: 10 file, circa 3200 righe.

```
rtos/scheduler/       scheduler.vasm, sched_isr_exit_to.vasm
rtos/services/        wait, semaphore, mutex, mailbox (messageHandling.vasm)
rtos/timeout_manager/ timeout_manager.vasm
generic/              queue, pool, timeout (con message.vinc)
```

Le istruzioni contate in quei file (con `grep`):

```
nessuna   istruzione float, accesso a byte o a 16 bit (lb, sh...),
          accesso a 64 bit (ld, sd), shift, divisione, salto
          indiretto (puntatori a funzione)
una       mul, in prio_pcb: l'indirizzo dell'elemento i di un array
```

Il kernel lavora **tutto a parole di 32 bit**: interi, contatori e
puntatori.

### 4.1 Entra

| costrutto | dove lo usa il kernel |
|---|---|
| `uint32`, `sint32` | stati, contatori, tempi. Con segno: le risorse del semaforo (negative = task in attesa), il contatore della mailbox (−1 = un task aspetta), `WAIT.pending` (−1) |
| `boolean` | `sched_ready_above` («c'è un pronto più in alto?») |
| `struct`, anche annidate | `TCB` contiene `LINK`; `PCB` e `MUTEX` contengono `HEAD`; `MESSAGE` e `BLOCK` contengono `LINK` |
| puntatori a struttura, anche dentro le strutture | `TCB.pcb`, `MUTEX.owner`, `PAYLOAD.replyMailbox`; `NULL` come «nessuno» (`PCB.preempted`) |
| confronto fra puntatori, `==` e `<` | `<` fra due puntatori nello stesso array è **la priorità**: un `PCB` più basso nell'array è un livello più alto (`task_ready`, `mutex_lock`, la coda ordinata di `sem_wait`) |
| array di strutture, globali | `pcb0..pcb7` (8 `PCB`), `tmo_vector` (10 `DESCRIPTOR`), i blocchi del pool |
| indice di array, `&a[i]` | `prio_pcb`: il livello i → il suo `PCB` (l'unica `mul`) |
| variabili globali e `static` | `current` (globale), `g_resched` (solo dello scheduler), `tmo_now` |
| `if`/`else`, `while`, `for`, `return` anticipato | ovunque; i cicli di scansione sono **limitati da un contatore** (`queue_api.vinc`, `queue_peek`), mai dalla fine di una lista che potrebbe essere corrotta |
| funzioni con fino a 4 argomenti, un valore di ritorno | `timeout_arm` ne ha 4 |
| parametri di uscita, `T**` | oggi alcune routine restituiscono due cose (`buf_alloc`: l'esito in r1 e il blocco in r2). In C: l'esito come valore, il blocco attraverso un puntatore |
| una funzione che non torna | `dispatcher`, il ciclo di `tmgr_task`, il `halt` di una seconda `receive`. In C11: `_Noreturn` |
| `#include`, `#define` di costanti, `#ifdef` | gli header; `READY`, `QUEUE_OK`, `POOL_D16`...; la strumentazione `MARKS` |

### 4.2 Resta fuori

Il kernel non li usa, quindi VC non li accetta, almeno all'inizio:

```
puntatori a funzione       nessun salto indiretto nel kernel
ricorsione                 nessuna: lo stack di ogni task ha una misura nota
memoria dinamica           niente malloc: i pool sono statici
union, campi di bit        mai usati
goto, switch               i salti a un'uscita comune diventano if/return;
                           pool_class_exact e' una catena di if
volatile                   lo stato condiviso con le ISR si tocca solo fra
                           irq_save e irq_restore (vedi sotto)
macro con argomenti        la strumentazione (DBG_OPEN...) diventa una
                           chiamata all'HAL
funzioni variadiche,
stringhe, float, 64 bit,
shift, divisione           mai usati dal kernel
```

Una voce entra dopo, se un programma VC la chiede e l'utente approva: è la
regola contro la deriva.

**Una struttura per valore: mai (deciso il 28/12, §3.131).** Non è una
voce che aspetta un programma che la chieda: una struttura non si passa e
non si restituisce per valore, si passa un puntatore. Il passaggio per
valore è una copia che decide chi chiama una funzione, non chi scrive il
punto in cui serve: costa stack e cicli che nel sorgente non si vedono.
`vc` lo rifiuta come regola, non con «non ancora in vc». Diverso è copiare
**apposta**, in una locale struttura (`msg = *slot;`, per liberare presto lo
slot di un anello): quella entra, col passo delle locali in memoria.

**`volatile`, perché no.** Una variabile che un'ISR e un task toccano
tutti e due (`g_resched`, `tmo_now`, `WAIT.pending`) si legge sempre fra
`irq_save` e `irq_restore`. Sono chiamate a funzioni esterne, e né `vc` né
`gcc` spostano un accesso alla memoria attraverso una chiamata. Sulla Pico,
con due core, servono anche le barriere (le `DMB`, §3.109): appartengono
all'HAL. `volatile` serve ai registri dei dispositivi, che stanno nella
lista della macchina.

### 4.3 Deciso il 27/12: le quattro regole che l'elenco richiede

**a. La struttura e il suo primo campo.** Le liste del kernel sono
*intrusive*. Il nodo `LINK` sta a offset 0 dentro `TCB`, `MESSAGE` e
`BLOCK`, e il puntatore alla struttura **è** il puntatore al nodo
(`tcb.vinc`, `queue.vinc`). La coda di una mailbox contiene a volte task e
a volte messaggi. In C serve un cast:

```c
LINK* n = (LINK*)tcb;         /* la struttura -> il suo primo campo */
TCB*  t = (TCB*)n;            /* e indietro */
```

Il C lo permette (C11 §6.7.2.1, comma 15). MISRA lo scoraggia (regola
11.3). **Deciso:** VC accetta un cast fra puntatori a struttura **solo**
in questa forma, verso il primo campo e indietro, e `vc --check` lo
verifica.

**b. Le costanti con `#define`, senza `enum`.** In C le costanti di un
`enum` sono `int`, cioè un tipo che VC rifiuta per nome. **Deciso:**

```c
#define READY      0u
#define QUEUE_OK   0u
```

**c. L'aritmetica dei puntatori: solo indici e `++` su un array.** Il
kernel scorre gli array (`PCB`, `DESCRIPTOR`) con un puntatore che avanza
di un elemento: in C, `p++` o `&a[i]`. L'unica eccezione è `pool_fill`,
che avanza di una misura passata come argomento (16 o 32 byte di dati).
**Deciso:** niente aritmetica su `uint8*`; `pool_fill` diventa una
funzione per classe di blocchi, ognuna sul suo array tipato.

**Riletto il 28/12 (§3.132): `p++` rimandato, non tolto.** Il «puntatore che
avanza» l'avevo preso dall'assembly, ed era una traslitterazione: in C le
scansioni del kernel si scrivono con un indice (`pcb[i]`), e il settimo
passo non ha `p++`. Resta nel confine: entra quando un programma lo chiede,
e l'utente ha detto che prima o poi servirà.

**d. Gli inizializzatori designati, per le globali.** Il TCB del super
task nasce con `nopreempt = 1`: oggi lo fa la direttiva `.supertask`
dell'assemblatore. In C:

```c
TCB super_tcb = { .nopreempt = 1u };
```

**Deciso:** una globale si inizializza solo con costanti; con i nomi dei
campi per le strutture, con la lista per gli array. Il resto parte a zero,
come oggi.

### 4.4 Deciso il 27/12: il confine con l'HAL, e cinque routine che restano in assembly

Il kernel non tocca mai il ferro (§3.109, verificato): nessuna `mfpsw`,
`mtpsw`, `reti`. Passa solo dall'HAL:

```
irq_save, irq_restore      la sezione critica: irq_save restituisce la psw,
                           irq_restore la rimette.
                           In C: uint32 s = irq_save(); ... irq_restore(s);
ctx_restore, hal_ctx_block il contesto di un task, OPACO (TCB.sp)
hal_ctx_block_super        quello leggero del super task
```

**Il problema.** Cinque routine dello scheduler maneggiano il **proprio
indirizzo di ritorno** o non tornano attraverso una `ret`:

```
task_block, task_yield,    passano r15 (dove riprendere) a hal_ctx_block
task_block_super
sched_isr_exit             riceve il contesto dell'interrotto dall'ingresso
                           della trap
dispatcher                 salta a ctx_restore, che non torna
```

Il C non può dire «riprendi da dove mi hanno chiamato»: è proprio il
lavoro di un cambio di contesto. **Deciso:** nella prima fase restano in
`.vasm`, nella lista della macchina. In VC va il resto: gli algoritmi
(`scheduler`, `sched_preempt`, `task_ready`, `sched_ready_above`,
`prio_pcb`) e i servizi. Un'interfaccia dell'HAL chiamabile dal C, per
esempio `hal_switch(da, a)`, è un lavoro a parte. Sulla Pico cambia
comunque, perché il Cortex-M33 commuta con PendSV (§3.109).

### 4.5 Deciso il 27/12, col secondo passo di `vc`: le regole del corpo

Il C le lascia libere, e il secondo passo di `vc` (§3.127: le locali,
`if`, `while`) ne aveva bisogno. Tutte e quattro vengono da MISRA:

```
le graffe sono obbligatorie dopo if, else e while          MISRA 15.6
  if (n > 1u) return 1u;  e' rifiutato. else if e' ammesso
una locale nasce con un valore                             MISRA 9.1
  uint32 x;  e' rifiutato, si scrive uint32 x = 0u;
una locale non nasconde un nome visibile                   MISRA 5.3
  ne' un parametro ne' un'altra locale; due blocchi fratelli
  possono avere ognuno la sua i
l'assegnamento e' un'istruzione, non un'espressione        MISRA 13.4
  if (x = n) e a = b = 0u sono rifiutati
```

E una del C, che `vc` controlla: una funzione che restituisce un valore non
arriva in fondo senza `return` (C11 6.9.1). Il controllo è prudente: vale
un `return` in fondo al blocco, o un `if`/`else` con un `return` in fondo a
tutti e due i rami.

### 4.6 Deciso il 27/12, col quinto passo di `vc`: le chiamate

```
una chiamata per istruzione: da sola (f(x);), o come valore intero di
un'inizializzazione, di un assegnamento o di un return, o come
condizione intera di if e while. f(g(x)) e f(a) + g(b) sono rifiutati:
il risultato di una chiamata non sopravvive a un'altra, cosi' nessun
temporaneo attraversa una chiamata (il motivo dal 28/12, sotto)
le dichiarazioni danno un nome ai parametri                        MISRA 8.2
la definizione combacia con la dichiarazione: stessi tipi, stessi
nomi                                                               MISRA 8.3
il risultato non si ignora: (void)f(x) se e' voluto                MISRA 17.7
la ricorsione si rifiuta, anche indiretta (4.2). Fra file diversi
vc non la vede: una funzione esterna ha il corpo altrove
```

Una funzione si dichiara prima di chiamarla (il C99 non ha dichiarazioni
implicite); una dichiarata e non definita nel file diventa un `.extern`.
`void` è solo un tipo restituito.

**MISRA 13.2 è una regola per chi scrive (deciso il 28/12, §3.131).** Il C
non fissa l'ordine in cui si valutano gli operandi: in `current->state =
f(a)` non dice se `current` si legge prima o dopo la chiamata, e se `f`
cambia `current` lo stesso sorgente ha due significati. È un baco di chi
scrive, come un puntatore che punta al posto sbagliato, e `vc` non lo
controlla: un controllo sulla sintassi rifiuterebbe anche il codice
innocente. `vc` fa **prima la chiamata, poi l'indirizzo**; `gcc -m32` legge
`current` prima (misurato il 28/12, a `-O0`, `-O1` e `-O2`). Un programma
che ne dipende dà quindi numeri diversi su `vcpu_sim` e sulla Pico, e
l'oracolo lo mostra se un caso passa di lì. La regola «una chiamata per
istruzione» resta, ma per il backend: nessun temporaneo attraversa una
chiamata.

### 4.7 Deciso il 28/12, col sesto passo di `vc`: le strutture e i puntatori

```
le strutture   typedef struct T { ... } T; il tag e' il nome. Dentro
               la struttura, e per un tipo definito dopo, struct T*.
               I tipi si dichiarano a livello di file
i campi        uint32, sint32, puntatori, strutture gia' definite
               (annidate per valore). boolean e i tipi stretti: non
               ancora (un byte in memoria)
per valore     una struttura non si passa e non si restituisce: MAI
le locali      la locale struttura, la copia intera, &locale: col
               passo delle locali in memoria (4.9; il tipo in un
               blocco, riletto il 29/12, e' aperto)
i puntatori    a uint32, sint32, a una struttura, a un puntatore; come
               parametri, locali, valore restituito. void* non e' VC
NULL           l'unica costante puntatore nullo: p == 0 rifiutato,
               la condizione si scrive p != NULL               MISRA 11.9
i cast         fra puntatori solo struttura <-> primo campo, anche a
               catena (PCB -> HEAD -> LINK); niente puntatore <->
               numero                                MISRA 11.3, 11.4
i confronti    == e != fra puntatori dello stesso tipo o con NULL; il
               < viene con gli array                          MISRA 18.3
l'aritmetica   nessuna sui puntatori (4.3c)                   MISRA 18.4
&              su una globale o un campo (&g, &p->f, &g.f); *p
le globali     a livello di file, partono a zero, senza
               inizializzatore; extern per quelle di un altro file
               (anche l'assembly), static per quelle del file
```

La disposizione è quella del C coi puntatori a 4 byte (sezione 6): oggi
ogni campo è una parola, e gli offset sono quelli dei `.vinc` del kernel. Li
controlla un test col chiamante in assembly che include i veri `tcb.vinc` e
`semaphore.vinc`: l'oracolo non li vede, perché `gcc` e `vc` sarebbero
d'accordo anche con un offset sbagliato.

---

### 4.8 Deciso il 28/12, col settimo passo di `vc`: gli array e il `for`

```
gli array     solo globali: T a[N]; con N costante fra 1 e 2^20. Gli
              elementi: uint32, sint32, puntatori, strutture. extern
              con la misura (extern PCB pcb[8];). Non ancora: un array
              in una struttura, locale, di array, di boolean
un parametro  si scrive T* a, non T a[]
a[i]          solo su un array; p[i] no (4.3c). L'indice e' uint32 o
              sint32; costante, sta fra 0 e N-1. Un indice variabile
              fuori e' di chi scrive: nessun controllo a runtime, come
              il C
il nome       da solo vale &a[0], come in C; &a si scrive &a[0] o a; un
              array non si assegna (nemmeno in C)
x++ e x--     sugli interi, da soli o nel passo del for; mai in
              un'espressione                                   MISRA 13.3
              su un puntatore: rimandati (4.3c)
i confronti   < <= > >= fra puntatori dello stesso tipo, senza segno.
              Che puntino nello stesso array e' di chi scrive  MISRA 18.3
il for        for (init; cond; passo) { }: i tre campi ci sono; init e'
              una locale con valore o un assegnamento; il passo e' x++,
              x-- o un assegnamento. La locale di init vive nel for. Il
              ciclo infinito si scrive while (TRUE). Il resto di MISRA
              14.2 e' di chi scrive
```

**Aggiunte scrivendo il codice (§3.133), approvate il 29/12 (§3.137):**

```
*p++          rifiutato: in C e' *(p++), il ++ postfisso lega piu' del *,
              e cambia p. Si scrive (*p)++ per cambiare *p. Senza questa
              regola vc lo leggeva (*p)++: un altro senso, in silenzio
++x           rifiutato: in VC si scrive x++ (una forma sola)
p < NULL      rifiutato: in C un confronto d'ordine col puntatore nullo
              non e' definito; NULL va solo con == e !=
il passo del  non e' una chiamata: x++, x-- o un assegnamento
for
```

**Come si abbassa.** `a[i]` è l'indirizzo di `a` più `i` per la misura di un
elemento: con `i` costante è un offset (`pcb[3].queue.count` →
`load32u [t + 56]`), con `i` variabile una `mul` (operazione nuova dell'IR,
solo per l'indice) e una `add`. L'indice scalato si calcola prima
dell'indirizzo dell'array, così l'indirizzo non tiene un registro mentre si
calcola un indice composto (`segni[j - 1]`, §3.133). Il `for` è un `while`
col passo in fondo al corpo. Nessuna ottimizzazione: ogni `pcb[i]` ricalcola
`li`, `mul`, `li`, `add`, e la scansione di `sched_ready_above` costa circa
20 istruzioni per livello contro le 7 dell'assembly. Lo dirà la misura di
`semaphore`.

### 4.9 Deciso il 29/12: le locali in memoria, la locale `static`, il tipo nel blocco

Il passo 8 della sezione 9, diviso in tre commit (8a, 8b, 8c). Il
kernel le usa poco: `semaphore` niente (ogni routine che chiama
restituisce una cosa sola, riletto in `semaphore.vasm`); `&locale` serve
al chiamante di `buf_alloc` (`tmgr_drain`, `timeout_manager.vasm:135`),
che riceve l'esito in r1 e il blocco in r2. La copia intera non ha un uso
nel kernel: entra perché decisa il 28/12 (4.2), con un anello scritto per
il test.

**8a, le locali sullo stack:**

```
due specie     in registro, come oggi (un registro o una cella da 8
di locali      byte); IN MEMORIA: le locali struttura, e le intere di
               cui si prende l'indirizzo in un punto qualunque della
               funzione. Casa fissa nella memoria del frame per tutta
               la funzione; si leggono e si scrivono con load e store
la locale      nasce con una copia di una struttura dello stesso tipo:
struttura      MSG m = *slot; (anche p->f, una globale, a[i], un'altra
               locale). { 0 } entra con l'8c, qui sotto; { .a = x }
               aspetta un programma che lo chieda            MISRA 9.1
la copia       dst = src fra due strutture dello stesso tipo, da e
intera         verso qualunque cosa si assegni (*slot = m, g = m). Per
               valore (parametro, ritorno, espressione): MAI (4.2)
&m, &m.f, &x   dove va un puntatore. Che l'indirizzo non sopravviva
               alla funzione e' di chi scrive                MISRA 18.6
               (gcc -Wall -Werror nell'oracolo ferma return &m e g = &m:
               verificato il 29/12)
```

`&locale` solo come argomento di una chiamata, proposto da Claude, è
ritirato: restringeva chi scrive per semplificare il futuro ottimizzatore
(§3.134: l'ottimizzatore non è il programmatore).

**L'IR**: `d = addrlocal m` (un `ptr`: la casa in memoria; il backend fa
`addi d, r14, off`), e `copy [a], [b], n`: n byte in blocco, un'istruzione
sola, che il backend di oggi srotola in `lwu`/`sw` parola per parola. Le
due nascono con la loro semantica nell'interprete (sezione 8).

**Deciso il 1° gennaio 2027** (§3.145, l'utente: «vai»), proposto da Claude
per contrasto:

```
local m: 8 byte    nell'IR, in testa alla funzione: memoria con un
                   indirizzo, senza tipo, come "global". Una var resta un
                   valore senza indirizzo; un nome e' una cosa sola
copy [a], [b], n   a e' la destinazione, come in store; n un multiplo di
                   4; senza offset (l'indirizzo si calcola prima)
& su un parametro  si': nel C un parametro e' una locale (l'utente: «ok»).
                   All'ingresso passa dal registro alla sua memoria. Il
                   costo vero e' un altro: ogni lettura dopo e' una load,
                   perche' chi ha ricevuto &n puo' averlo cambiato
& su un boolean    no: "un boolean in memoria non ancora in vc", come in
                   una struttura (la regola 13, il byte, e' aperta)
mai scritto        l'interprete sa per ogni byte di una locale se e' stato
                   scritto, e una load o una copy che legge un byte mai
                   scritto si ferma. Il verificatore non puo': l'indirizzo
                   si calcola, anche in un'altra funzione. Piu' severo del
                   C sulla copy di una struttura scritta a meta' (6.2.6.1p6
                   la permette): da VC non nasce; allargare dopo si puo'
la locale del giro una locale nata dentro un giro di un forall (la
                   chiamata dal corpo) e' di quel giro, come le variabili
                   del giro: il controllo degli accessi non la guarda per
                   i forall aperti quando e' nata
due commit         prima l'IR (scritto a mano, con l'interprete e su
                   vcpu_sim), poi il C
local nella firma  (§3.146, l'utente: «credo vada bene») un parametro di
                   cui si prende l'indirizzo e' "func misura(local n:
                   u32)": una locale che nasce col valore dell'argomento.
                   Un oggetto del C, un nome nell'IR; il backend la scrive
                   nel prologo (sw r1, 8(r14)) al posto di mov r10, r1
chi va in memoria  lo decide lower.c: le strutture, e le variabili di cui
                   il corpo prende l'indirizzo in un punto qualunque
```

I predecessori: `alloca` e `memcpy` di LLVM (e `mem2reg`, che riporta in
registro le locali di cui nessuno prende l'indirizzo: la stessa divisione,
qui fatta dall'abbassamento); le variabili *addressable* di gcc; per il
«mai scritto», Memcheck di Valgrind e MemorySanitizer.

**Il frame**: dopo r15, r10..r13 e le celle, la zona delle locali in
memoria, ognuna della sua misura, allineata a 4; la zona si arrotonda a 8.
Il commento le nomina: `; frame di 48 byte: r15 r10, 1 cella, msg 16
byte, buf 4 byte`. Una foglia con una locale struttura ha un frame.

**8b, la locale `static`:**

```
static T x;    in un corpo: il nome vale nel blocco, la memoria e' quella
               di una globale (.data, non .global). Parte a zero, senza
               inizializzatore, come le globali. &x e' sempre lecito: la
               memoria non muore al return                   MISRA 8.9
il simbolo     _S1, _S2...: un nome _X nei sorgenti vc lo rifiuta, come
               per le etichette _L1. Il commento: ; f: x, 4 byte
per chi scrive e' condivisa fra i task che chiamano la funzione, come una
               globale: se due task la toccano, fra irq_save e
               irq_restore (4.2)
```

L'uso viene dall'utente («a volte definisco nelle procedure `static tipo
nomeVariabile`»); il predecessore è l'`own` dell'Algol 60.

**Deciso il 1° gennaio 2027** (§3.147, l'utente: «vai»), proposto da Claude:

```
nell'IR       una globale col nome della funzione: "global cella.c: 4
              byte, static" (f.x.2 in un blocco fratello). Il punto non
              puo' stare in un nome del C; i messaggi dell'interprete
              dicono cella.c+4. Il lettore la vuole static
nel .vasm     _S1, _S2... come deciso sopra: l'assemblatore legge cella.c
              come il campo di una struttura. Il nome dell'IR in commento
i tipi        quelli di una globale, anche gli array (l'array locale
              "non ancora" era lo stack); il boolean no, come le globali
dove          come istruzione in un blocco, non nel for
```

**8c, il tipo nel blocco e `{ 0 }`** (chiuso il 29/12, sera, §3.137):

```
il tipo in     typedef struct { ... } REC; in un corpo: il nome vale nel
un blocco      blocco. Un nome del blocco non nasconde un nome del file:
               vc lo rifiuta                                 MISRA 5.3
{ 0 }          REC r = { 0 }; per ogni locale struttura, non solo per
               quelle col tipo del blocco: e' l'unico modo di far nascere
               una locale di un tipo che fuori dal blocco non esiste
MISRA 2.7      un parametro inutilizzato: vc lo rifiuta (oggi lo
               rifiutava solo l'oracolo, gcc -Wextra -Werror). Chi lo
               vuole inutilizzato apposta, per una firma imposta, scrive
               (void)p; come in C
```

**Deciso il 1° gennaio 2027** (§3.148, l'utente: «vai»):

```
i nomi dei     un nome di tipo e' unico nel file, anche fra blocchi
tipi           diversi: MISRA 5.6 e 5.7 (a memoria), piu' della 5.3
               scritta sopra. Chi legge REC sa di quale si parla
{ 0 } nell'IR  zero [a], n: tutto l'oggetto a zero (l'utente: «si puo'
               usare A se scrivo MSG m = { 0 } e B quando si inizializza
               campo per campo?»). Il C11 (6.7.9, a memoria) vuole a zero
               anche il riempimento; Claude aveva detto il contrario, e si
               e' corretto. I campi assegnati restano store
{ 0 } e basta  { 0u } "si scrive { 0 }"; su un intero no; su una static
               no (parte gia' da zero, nessuna istruzione)
(void)         solo su un parametro; una locale inutilizzata si toglie
```

**Debito, coi tipi stretti:** una struttura coi buchi di riempimento,
riempita campo per campo e poi copiata, fa leggere alla `copy` byte mai
scritti, e l'interprete si ferma. Si decide allora: la `copy` ignora il
riempimento, o lo segna in un altro modo.

**L'argomento dell'utente: l'incapsulamento.** Un record registrato come
array di byte; una procedura lo legge e lo elabora, e produce qualcosa che
userà il chiamante. La struttura con cui la procedura vede il record è un
suo dettaglio: il chiamante vede solo ciò che lei produce, e nessun altro
deve poterla nominare. È il principio della `static` locale (MISRA 8.9)
applicato a un tipo. Claude aveva obiettato «chi lo usa?»: questo caso.

**Il debito: dai byte alla struttura.** L'esempio intero chiede ciò che VC
non ha ancora: gli array di byte (i tipi stretti, dopo `semaphore`), un
layout che combaci col record (con soli `uint32` non può), e un modo
lecito di passare dai byte alla struttura. In C è `memcpy(&r, buf, sizeof
r)`: leggere i byte con un puntatore a struttura viola l'aliasing stretto
(6.5p7), e `gcc` ottimizzando ci conta. Si decide coi tipi stretti; fino
ad allora la locale nasce da `{ 0 }` e si riempie campo per campo.

Le quattro regole del 4.8 (`*p++`, `++x`, `p < NULL`, la chiamata nel
passo del `for`): **approvate** il 29/12.

## 5. La macchina

Ciò che `vcpu_sim` fa e che il C lascia aperto, o diverso. Tutto **deciso
e fatto**.

```
interi modulo 2^64                 add, mul che traboccano; INT64_MIN / -1
                                   = INT64_MIN, resto 0   (§3.111, 1f4e9a0)
divisione intera per zero          la macchina si ferma, codice d'uscita 4
                                   (§3.111; divu e remu in §3.115)
fdiv per zero                      il risultato IEEE: +inf, -inf, NaN
                                   (§3.118 punto 15, §3.120, 0d4581d)
shift per registro                 contano i 6 bit bassi, come RV64 (§3.116)
shift per immediato                l'assemblatore rifiuta fuori da 0..63
accessi a byte e a 16 bit          lb lbu lh lhu lwu sb sh (§3.112)
salti e confronti                  blt bge bltu bgeu, slt sltu (§3.114)
indirizzi                          modulo 2^64; fuori dalla memoria: bus
                                   fault, codice 3 (bc82666)
istruzione vettoriale              sul ramo scalare la CPU non ha l'unita':
                                   codice 5 (§3.123)
```

Il principio (§3.110): **dove il risultato esiste, la macchina lo dà; dove
non esiste, si ferma.** VC eredita questa macchina: un programma VC che
divide per zero si ferma come il C su un Cortex-M33 con la trap della
divisione accesa (§3.110: sulla Pico va accesa).

---

## 6. Le strutture: una sorgente sola

**Proposto in §3.109, deciso il 27/12.** Oggi le strutture sono scritte in
`.vinc` (`.struct TCB` ... `.ends`). Con VC la sorgente diventa **l'header
C**, e `vc` **genera i `.vinc`** con gli offset. L'assembly che resta (le
cinque routine della sezione 4.4, l'HAL) li include come oggi.

```
tcb.h (VC)  ──vc──►  tcb.vinc (generato)  ──►  scheduler.vasm, l'HAL
            ──gcc──► la Pico, Linux
```

Una struttura scritta in un posto solo non può disallinearsi fra C e
assembly. Il kernel l'ha già pagata una volta: fino al 07/09/2026 i due
link del TCB erano riscritti a mano (`tcb.vinc`).

Le misure: ogni campo del kernel di oggi è una parola di 4 byte, puntatori
compresi (la sezione 3). Le regole di allineamento sono quelle del C con
puntatori a 32 bit: le stesse di `gcc -m32` e della Pico.

---

## 7. Cosa resta fuori: i vettori

La CPU scalare **non ha l'unità vettoriale**: sul ramo `scalare` un'istruzione
vettoriale ferma la macchina (§3.123). Quindi VC **non ha vettori**: né
tipi, né intrinseche.

I vettori sono della CPU vettoriale e del **suo** linguaggio (§3.119), il
cui seme è `docs/proposta-linguaggio-alto-livello.md`. Lì vanno anche:
- l'indice float di `vloadx`/`vstorex` (§3.118, punto e: un indice che non
  è un numero dà bus fault). Il codice si fa su `master`;
- le intrinseche con un ripiego scalare per `gcc`, proposte in §3.109 per
  un VC unico, prima della separazione.

---

## 8. Il compilatore

**Le fasi**, come la toolchain di oggi (assemblatore → oggetti → linker):

```
1  lessico e sintassi        dal testo all'albero sintattico
2  i tipi                    le regole delle sezioni 3 e 4. E' vc --check:
                             si ferma qui
3  l'abbassamento            dall'albero all'IR (sotto): qui vivono le
                             regole del C, promozioni e troncamenti
4  il backend                dall'IR al .vasm, quasi uno a uno. Registri
                             semplici: i temporanei su r1..r13, lo spill
                             sullo stack
5  la toolchain di oggi      asm → .vo → ld → .vx
```

Il `.vasm` generato si legge: ogni riga di VC diventa un commento sopra le
sue istruzioni. Nella proposta di settembre era un'estensione
(`vc --emit-asm`); qui è il default, perché i budget del kernel si
misurano sul `.vasm`.

### Deciso il 27/12: un linguaggio intermedio, l'IR

L'**IR** (*Intermediate Representation*) è il gradino fra l'albero
sintattico e l'assembly. L'ha proposto l'utente; la forma è questa:

- **piccolo e nostro**: testo leggibile, una operazione per riga, «a tre
  indirizzi», su registri virtuali senza limite (`t1`, `t2`...);
- **senza SSA**: un registro virtuale si può riassegnare. SSA serve alle
  ottimizzazioni, e all'inizio non se ne fanno;
- **niente LLVM IR**: è enorme, e il progetto dipenderebbe da LLVM;
- **visibile**: `vc --emit-ir` lo scrive, come oggi `.vo` e `.vx` stanno
  fra un passo e l'altro.

Un esempio, `sem->resources = sem->resources + 1` con `resources` un
`sint32` (la forma vera, dal sesto passo, §3.131):

```
t1 = load32s [sem + 8]   ; s: esteso col segno, come vuole il patto
t2 = add t1, 1
t3 = sext32 t2           ; sint32: la regola 16, riporta a 32 bit
store32 [sem + 8], t3
```

La load dice come estende il valore (`load32u` con zeri, `load32s` col
segno): così il valore entra nel registro già nella forma del patto, senza
un `sext32` in più. L'indirizzo di una globale è `addr g`.

(Riletto il 29/12: «nel registro» e «la forma del patto» sono di
`vcpu_sim`, non del C. Con l'IR esatto lo stesso esempio si scrive
`load.s32`, `add`, `wrap.s32`, `store.s32`: qui sotto, «Deciso il
29/12».)

Perché:
1. le regole del C (promozioni, troncamenti, confronti con e senza segno)
   diventano righe che si leggono: un risultato sbagliato dice se l'errore
   è nel capire il C o nello scegliere le istruzioni;
2. il backend diventa quasi uno a uno, e i registri veri si scelgono solo
   lì;
3. il VC vettoriale lo può riusare per la sua parte scalare (cicli,
   indirizzi, chiamate);
4. le ottimizzazioni misurate (`addw` del punto 16) si fanno nell'IR, senza
   toccare il resto: come, lo dice il principio del 28/12, qui sotto.

**La regola: l'IR non conosce la CPU.** Niente `r14` o `r15`, niente
istruzioni che esistono solo in `vcpu_sim`; la misura dei puntatori (4
byte, sezione 3) è un parametro. Tutto ciò che è della macchina sta nel
backend.

### Deciso il 28/12: un IR ricco di informazione, e decide il backend

**L'idea è dell'utente** (§3.134): l'IR si pensa al massimo
dell'ottimizzazione, e chi lo traduce in assembly decide se ciò che l'IR
permette è fattibile sulla sua CPU. Detta con la regola qui sopra, che resta
intera: l'IR porta **fatti** e **permessi**, mai **ordini**.

```
un fatto      cio' che e' vero del programma: "i cresce di 1 a ogni giro",
              "questo indirizzo e' pcb + 16 * i", "questi due array non
              si sovrappongono", "questa somma non trabocca"
un permesso   cio' che il linguaggio lascia libero: "queste n operazioni
              sono indipendenti", "questa riduzione si puo' riordinare"
un ordine     NO: "usa vmacc", "srotola quattro volte", "fai avanzare un
              puntatore di 16". Sono scelte della CPU: nell'IR gliela
              farebbero conoscere
```

**Perché decide il backend.** Lo stesso fatto porta a scelte diverse su CPU
diverse. In `sched_ready_above` scritta a indice l'indirizzo è `pcb + 16 *
i`, con `i` che cresce di 1:

- il backend di `vcpu_sim` non ha un indirizzamento con l'indice scalato
  (solo `lw off(r)`): gli conviene la **riduzione di forza**, un puntatore
  che cresce di 16, come l'assembly scritto a mano;
- un backend per una CPU con l'indice scalato nell'indirizzo lascerebbe
  l'indice com'è: la moltiplicazione la fa l'indirizzamento;
- per i vettori: «queste n operazioni sono indipendenti» diventa
  `setvl`/`vload` nel backend della CPU vettoriale, un ciclo in quello di
  una CPU scalare. È il ripiego scalare della sezione 7.

Restano del backend anche le ottimizzazioni che esistono solo dopo aver
scelto le istruzioni: i registri, l'ordine delle istruzioni per le
latenze, la scelta di un'istruzione composta (`vmacc`).

**Chi produce i fatti: il compilatore**, dalla semantica del linguaggio (il
`for` dice dov'è il ciclo e il suo passo; un'istruzione su array dice che
gli elementi sono indipendenti) o da un'analisi. **Non il programmatore**:
il C idiomatico deve compilare bene senza che chi scrive sappia com'è fatta
la macchina (§3.134). Un fatto sbagliato è peggio di nessun fatto, perché
il backend si fida e il programma cambia significato in silenzio.

**La regola che lo rende verificabile: un'annotazione si può ignorare senza
cambiare il significato del programma.** È il principio dei *metadata*
dell'IR di LLVM (`noalias`, `nsw`, i suggerimenti sui cicli: a memoria). Ne
viene il test: l'oracolo fa girare ogni programma due volte, col backend
che usa le annotazioni e con quello che le ignora, e i numeri devono essere
gli stessi. I mutanti dell'ottimizzatore si vedono lì.

**La forma**: annotazioni scritte nel testo dell'IR, leggibili come il
resto (`vc --emit-ir`), accanto all'operazione o al ciclo a cui si
riferiscono:

```
loop L3, induzione i = 0, passo 1
  t1 = addr pcb + i * 16 , affine(i)
```

La sintassi esatta si decide col passo dell'ottimizzatore (sezione 9), e
con lei se l'IR resta senza SSA (qui sopra: «all'inizio non se ne fanno»).

**Un backend RISC-V è possibile, non è nel piano.** Per la Pico il piano
resta `gcc` sullo stesso sorgente (§3.109). Un giorno un backend per
l'Hazard3 (RV32, testo `.s` per `as` di GNU) permetterebbe di misurare
`vc` contro `gcc` sullo stesso core. ARM costerebbe molto di più
(Thumb-2, le convenzioni di chiamata dell'M33, il pico-sdk), e non si
prevede.

### Deciso il 29/12: un IR esatto, unico, con la sua semantica

**Da dove viene** (§3.135). Per provare l'IR da solo serve un interprete
che lo esegua, e per scriverlo serve la semantica di ogni istruzione.
Cercandola si è visto che l'IR di oggi viola la regola qui sopra:
`lower.c` dice «l'IR lavora su registri più larghi di 32 bit», cioè un
valore dell'IR è un registro di `vcpu_sim`. L'utente ha proposto
l'**aritmetica esatta**: un'istruzione dà il risultato dell'aritmetica
binaria (`u32 * u32` è sempre un numero a 64 bit), e l'IR diventa
indipendente dall'hardware; e l'ha voluto indipendente anche dal
linguaggio.

**Un IR solo, non uno per tipo di CPU.** Uno scalare, uno DSP e uno
vettoriale sarebbero tre semantiche, tre interpreti, e un programma
vettoriale che non gira più sulla CPU scalare (il ripiego della sezione 7).
Il criterio per ciò che entra viene da come è fatto il testo dell'IR.

**Due specie di righe: le istruzioni e le annotazioni.** (I nomi del
29/12, sera: prima si diceva «operazione» e «fatto», e non era chiaro.)
Sul ciclo di `sched_init`:

```
un'istruzione    dice COSA calcolare: "chiama queue_init su questo PCB",
                 "scrivi 0 in preempted", "somma 16", "riduci modulo
                 2^32". Se la togli il programma fa un'altra cosa
un'annotazione   dice una cosa VERA del calcolo, perche' un backend vada
                 piu' veloce: "questo ciclo fa 8 giri", "il puntatore
                 cresce di 16", "i giri non dipendono l'uno dall'altro".
                 Se le togli tutte il programma fa lo stesso, forse piu'
                 lento. Sono i fatti e i permessi del 28/12, qui sopra
```

La prova, per decidere dove va una cosa: **toglila e fai girare il
programma.** Se i numeri cambiano è un'istruzione; se restano uguali è
un'annotazione. Ne vengono tre regole: l'interprete esegue le istruzioni e
salta le annotazioni; ogni backend sa fare ogni istruzione e può ignorare
ogni annotazione; l'oracolo fa girare il programma con e senza annotazioni,
e i numeri devono coincidere.

```
la riduzione modulo 2^n    istruzione: 0 - 1 da' -1 o 4294967295
la saturazione del DSP     istruzione: 200 + 100 in 8 bit da' 255 o 44.
                           La CPU scalare la fa con un confronto
il MAC sugli interi        annotazione: moltiplica e somma, fuso o no,
                           da' lo stesso numero
il MAC sui float (FMA)     istruzione: arrotonda una volta, mul e add due,
                           e l'ultima cifra cambia. Stessa istruzione
                           della macchina, specie opposta: decide la
                           semantica, non l'hardware
"giri indipendenti"        annotazione (il forall, qui sotto)
la riduzione sui float     istruzione, due: ordinata e libera (qui sotto).
                           L'ordine cambia il risultato
"non si sovrappongono",    annotazioni
l'indirizzo circolare
(il "% N" resta
istruzione), i cicli
hardware
```

**Una correzione al 28/12.** Lì «questa riduzione si può riordinare» è
fra i permessi. Sugli interi, con l'aritmetica esatta, è vero; sui float
no, perché riordinare cambia i numeri, e un permesso che cambia i numeri
non si può ignorare: per la regola del 28/12 non è un permesso.

**Ogni backend realizza ogni istruzione**: ciò che la CPU non ha, lo fa con
ciò che ha (una saturazione con un confronto, un vettore con un ciclo, un
`u64` su una CPU a 32 bit con due somme e il riporto). È la
*legalizzazione* di LLVM. Il predecessore più vicino all'idea di un IR per
più domini è **MLIR** (2019): i suoi «dialetti» però sono livelli di
astrazione, non tipi di CPU, e un programma scende fino a una CPU qualunque.

**Indipendente dal linguaggio**: niente del C entra come istruzione. Le
promozioni, l'ordine di MISRA 13.2, il `boolean` li traduce l'abbassamento
in istruzioni generali (riduzioni, sequenze, valori 0/1). Il linguaggio
della CPU vettoriale userà lo stesso IR (motivo 3, qui sopra).

**La configurazione: solo ciò che il programma vede.** La misura dei
puntatori e dei tipi, gli allineamenti: cambiano gli offset e `sizeof`, e
stanno in testa al testo dell'IR, come il `target datalayout` di LLVM:

```
memoria: puntatore 4, u32 4, s32 4, allineamento 4
```

La larghezza dei registri no: nessun programma la vede (un `uint32` da' gli
stessi numeri a 32 e a 64 bit). È del backend.

**I valori.** Ogni valore ha un tipo: `u32`, `s32`, `ptr` (un indirizzo,
senza segno), `bool` (0 o 1), ed **esatto** per il risultato di
un'istruzione aritmetica. Un valore è un **numero intero**, non una
sequenza di bit: un `s32` può essere −1, non 0xFFFFFFFF. I tipi sono
parametrici nella larghezza (`u8` ... `u64`, `s8` ... `s64`): oggi `vc`
produce solo `u32`, `s32`, `ptr` e `bool`.

```
add sub          il risultato esatto: su due tipi a n bit sta in n+1 bit
mul              il risultato esatto: su due tipi a n bit sta in 2n bit
wrap.u32 a       a modulo 2^32, in [0, 2^32): la riduzione del C
wrap.s32 a       a modulo 2^32, in [-2^31, 2^31): come gcc -fwrapv
```

**Perché s33** (spiegato all'utente il 29/12, §3.138). Un u32 va da 0 a
2^32-1; la differenza esatta di due u32 va da 0 - (2^32-1) a (2^32-1) -
0. Può essere negativa, quindi ha il segno; arriva a ±(2^32-1), quindi
32 bit di valore più uno di segno: 33. Un s33 va da -2^32 a 2^32-1.
`3u - 5u` in C:

```
t1: s33 = sub x, y       ; t1 vale -2: il conto esatto
t2: u32 = wrap.u32 t1    ; t2 vale 4294967294: -2 modulo 2^32
```

```
u32 + u32          da 0 a 2^33-2                  u33
u32 - u32          da -(2^32-1) a 2^32-1          s33
s32 + s32, s32 - s32   da -2^32 a 2^32-2          s33
u32 * u32          da 0 a (2^32-1)^2 < 2^64       u64
s32 * s32          fino a 2^62                    s64
```

Il 33 non è un registro: è la misura del numero. `vcpu_sim` lo tiene in
64 bit; una CPU a 32 bit farebbe la `sub` modulo 2^32, perché il `wrap`
viene subito dopo e il trentatreesimo bit non serve. Che una `sub` non
vada sotto zero (in `mcd` si fa solo quando x > y) sarebbe
un'annotazione, e un backend la userebbe per togliere il `wrap`.

Il nome viene da `-fwrapv`, che l'oracolo usa già. Un conto del C su
`uint32` è un'istruzione esatta seguita da un `wrap.u32`; un conto il cui
risultato serve intero (`(uint64)a * b`, quando entrerà `uint64`) è il
`mul` da solo. Il backend decide quanto costa un `wrap`: su `vcpu_sim` due
shift; su una CPU a 32 bit niente; niente anche dove un fatto dice che il
valore ci sta già («questa somma non trabocca»). Il backend rifiuta, con un
errore interno, un valore esatto più largo di quanto sa tenere: con il VC di
oggi non succede, perché ogni istruzione del C finisce in un `wrap`, tranne
gli indirizzi.

**Le 16 istruzioni**, con il nome di oggi a destra (poi il `forall`, qui
sotto, col 7b; `addrlocal` e `copy` con l'8a, in fondo):

```
d = add a, b          a + b esatto; con a ptr, d e' ptr       add
d = sub a, b          a - b esatto                            sub
d = mul a, b          a * b esatto (oggi solo per l'indice)   mul
d = wrap.u32 a        a modulo 2^32 in [0, 2^32)              zext32
d = wrap.s32 a        a modulo 2^32 in [-2^31, 2^31)          sext32
d = set a cmp b       1 se vale, 0 se no: bool                set
d = a                 la copia, col tipo di d                 mov
L:                    un'etichetta                            label
goto L                                                        goto
if a cmp b goto L                                             if
d = call f(a, b)      gli argomenti hanno i tipi dei para-    call
                      metri; d il tipo restituito
ret a, ret            ret a: a ha il tipo restituito          ret
d = addr g            l'indirizzo della globale g: ptr        addr
d = load.T [a + k]    i byte di T da a+k, letti come T        load32u, load32s
store.T [a + k], b    b, di tipo T, scritto nei byte di T     store32
d = addrlocal m       l'indirizzo della locale m: ptr (8a)
copy [a], [b], n      n byte da b ad a, n multiplo di 4 (8a)
zero [a], n           n byte a zero da a: { 0 } (8c)
```

`cmp` è `== != < <= > >=` **senza segno nel nome**: si confrontano due
numeri, e i due operandi hanno lo stesso tipo. Se il confronto si fa con
`bltu` o con `blt` lo decide il backend dal tipo. `load.ptr` e `store.ptr`
sono quelli di un puntatore. Una costante è un numero, col tipo dell'altro
operando o della destinazione. Le variabili hanno il tipo dichiarato, in
testa alla funzione.

`mcd`, oggi e con l'IR esatto (il `.vasm` resta lo stesso):

```
func mcd(a, b)                    func mcd(a: u32, b: u32): u32
                                    var x: u32, y: u32
  x = a                             x = a
  y = b                             y = b
L1:                               L1:
  if x == y goto L2                 if x == y goto L2
  if x <=u y goto L3                if x <= y goto L3
  t1 = sub x, y                     t1 = sub x, y
  t2 = zext32 t1                    t2 = wrap.u32 t1
  x = t2                            x = t2
  ...                               ...
```

**Il testo dell'IR, e il lettore** (deciso il 1° gennaio 2027, §3.140).
`vc x.ir` legge un IR scritto a mano e ne fa quello che fa con l'IR di un
`.c`: lo verifica, lo stampa, lo esegue con l'interprete, lo passa al
backend. Perché il testo dica tutto, tre aggiunte a ciò che `--emit-ir`
scriveva il 29/12:

```
global celle: 48 byte, static       le globali, con la misura in byte:
global pcb: 128 byte                  esportata, static, o extern (in un
extern global coda: 12 byte           altro file, anche in assembly)
extern func queue_init(ptr)         le funzioni senza corpo, coi tipi
extern func prio(u32): u32
t1: s33 = sub x, y                  il tipo di un temporaneo, dove nasce
```

**Il tipo del temporaneo fa parte del testo**, nella forma `nome: tipo`
dei parametri e delle variabili; il 29/12 era un commento (`; s33`). Il
motivo: quando gli operandi sono tutti costanti, il tipo non si ricava
da niente. `3u + 5u` e `3 + 5` danno lo stesso `add 3, 5`, u33 il primo
e s33 il secondo; `-1` è `sub 0, 1`. Scritto, il lettore non indovina, e
un tipo sbagliato (`t1: u33 = sub x, y`) arriva al verificatore.

**Un confronto fra due costanti lo calcola l'abbassamento**, e il
verificatore lo rifiuta. Il tipo di un confronto (se il backend scrive
`slt` o `sltu`) viene dagli operandi, e fra due costanti non c'è; ma due
costanti dell'IR sono due numeri ≥ 0 (un negativo passa da una `sub`), e
il confronto ha una risposta sola. `return 3u < 5u` è `ret 1`, `!TRUE`
è 0: come `while (TRUE)`, che diventava già un `goto`.

Un nome `t` seguito da cifre è sempre un temporaneo: una variabile di VC
che si chiamasse `t1` darebbe un IR che il lettore rifiuta.

**Il verificatore**, in `vc`, sempre acceso dopo l'abbassamento; un IR
malformato è un errore interno:

```
i tipi          gli operandi hanno il tipo che l'istruzione vuole: store.T
                un T, cmp due valori dello stesso tipo, call i tipi dei
                parametri, ret il tipo restituito
i temporanei    scritti prima di essere letti, su ogni cammino; nessuno vivo
                attraverso una call o un'etichetta raggiunta da un salto
                all'indietro (oggi lo scopre il backend, ai registri r5..r9)
le etichette    ogni goto ha la sua; ogni funzione finisce in un ret
```

**L'interprete**, `vc --esegui-ir`, esegue l'IR senza backend e senza
`vcpu_sim`. Una tabella di valori per chiamata, gli interi esatti, una
memoria sua: ogni globale è un **oggetto** con la sua misura, a indirizzi
suoi. Si ferma con un messaggio su un accesso fuori da ogni oggetto (in C
un comportamento indefinito, qui visto), su una chiamata verso l'assembly
(il corpo non c'è), e dopo un tetto di istruzioni (un ciclo che non
finisce).

Col codice (29/12, §3.139, approvate dall'utente): si lancia `vc x.c
--esegui-ir x.casi`, e legge il `.casi` da sé, cosi' si usa anche a mano;
e dopo ogni istruzione **controlla che il valore stia nel suo tipo** (un
u33 in [0, 2^33)): un `wrap` mancante si ferma li', invece di diventare un
numero sbagliato più avanti. Si ferma anche su una globale `extern`, che
è in assembly come una funzione senza corpo.

- **I risultati**: una riga per caso del `.casi`, come il `main` di `gcc`.
  `tools/oracolo.py` mette le colonne una accanto all'altra:

```
gcc = IR = vcpu_sim     giusto
gcc ≠ IR = vcpu_sim     l'abbassamento: l'IR stesso e' sbagliato
gcc = IR ≠ vcpu_sim     il backend
gcc = vcpu_sim ≠ IR     l'interprete: la semantica scritta qui
```

- **La traccia**, solo con `--traccia <file>`: un'istruzione per riga, com'è
  scritta in `--emit-ir`, con i valori letti e scritti come interi (un `s32`
  −1 si legge −1). Un tetto di righe, poi `traccia troncata`; il file in
  `out/`, mai nello scratchpad (`/tmp` è RAM). Non entra in `ctest`: serve a
  capire un rosso.

Ciò che l'interprete non vede: gli offset sbagliati ma coerenti (resta
`vc_disposizione`), la convenzione di chiamata (resta `vc_esterne`), i
temporanei attraverso una chiamata (il verificatore), il costo.

**La `copy` dell'8a (4.9)**: due blocchi che si sovrappongono in parte non
sono ammessi, come in C (6.5.16.1: comportamento indefinito); lo stesso
blocco su se stesso sì. L'interprete si ferma su una sovrapposizione
parziale, come su un accesso fuori da un oggetto. **Le locali in memoria
nell'interprete** (§3.145): ogni chiamata crea un oggetto per ogni `local`,
col suo nome nei messaggi (`legge m+4, mai scritto`), e il `ret` lo fa
morire. Gli indirizzi dentro un caso non tornano indietro: un puntatore a
una locale morta non trova quella di una chiamata dopo, ed è fuori da ogni
oggetto.

**Il `forall`: i vettori senza un tipo vettore** (29/12, sera, chiesto
dall'utente: «lo metterei ora»; riscritto il 1° gennaio 2027, §3.140,
perché il testo del 29/12 non diceva da cosa si distingue).

**Un ciclo e un `forall`.** Nell'IR non c'è un `for`: un `for` o un
`while` del C diventano etichette e `goto` (`fino_a` in
`tests/vc/forma_ir.ir`), e i giri vanno **nell'ordine del C**: il giro 1
dopo il giro 0, e può usare ciò che il giro 0 ha lasciato. Il `forall` è
lo stesso ciclo **più un permesso**: esegui i giri in qualunque ordine,
anche tutti insieme, perché il risultato non cambia. Il corpo è uguale;
cambia ciò che la macchina può fare.

```
ciclo (goto)   i giri nell'ordine del C. Il caso normale: anche quando
               la dipendenza non c'e' ma non si sa dimostrarlo
forall         il permesso di ignorare l'ordine. Lo scrive il compilatore
               solo quando ha DIMOSTRATO che nessun giro tocca cio' che un
               altro scrive; in VC non c'e', si scrive sempre for
```

**Perché l'ordine conta**, su `a[i] = a[7-i]` con `a = [0 1 2 3 4 5 6 7]`.
La CPU scalare fa un giro alla volta: il giro 4 legge `a[3]`, che il giro
3 ha appena scritto, e il risultato è `[7 6 5 4 4 5 6 7]`. La CPU
vettoriale, con VL ≥ 8, fa tutte le letture e poi tutte le scritture: il
giro 4 legge il vecchio `a[3]`, e il risultato è `[7 6 5 4 3 2 1 0]`.
Stesso programma, due risultati: non è un `forall`, e il compilatore lo
lascia un ciclo. Il C dice il primo risultato, e `vc` deve dare quello,
baco del programmatore compreso: il compilatore non corregge. Un contatore
in memoria incrementato da ogni giro è lo stesso caso: otto corsie leggono
lo stesso valore, e si perdono sette incrementi.

Nell'IR il vettore non è un valore: è il `forall`, col corpo scritto per un
elemento solo e i tipi scalari. Quanti elementi alla volta, lo decide il
backend. Nel testo:

```
forall i: u32 in [0, n)
  t1: f32 = load.f32 [x + 4*i]    ; annotazione: indirizzo affine, passo 4
  t2: f32 = load.f32 [y + 4*i]
  t3: f32 = fmul a, t1
  t4: f32 = fadd t3, t2
  store.f32 [y + 4*i], t4
endforall
```

(È `y[:] = a*x[:] + y[:]`; `f32`, `fmul` e `fadd` non ci sono ancora, né
l'indirizzo `[y + 4*i]`, che oggi è una `mul` e una `add`.) È le due specie
insieme: un ciclo con le sue istruzioni, e l'annotazione «i giri sono
indipendenti». Si chiude con `endforall`, come `func` con `endfunc`.

```
il backend scalare      ignora il permesso: un passo forall -> ciclo (il
                        primo del compilatore a piu' passi, qui sotto) lo
                        fa diventare un ciclo in avanti, e il backend non
                        lo vede. Il ripiego della sezione 7 viene gratis
il backend vettoriale   strip-mining: setvl, e ogni istruzione del corpo
                        su VL corsie. Il load col passo 4 e' vload, con un
                        altro passo vload con lo stride, x[idx[i]] vloadx;
                        un if nel corpo e' vms* e vmerge, o le mascherate
l'interprete            controlla gli ACCESSI (qui sotto). E' l'unico
                        controllo che non dipende da un backend
il verificatore         le regole della regione, qui sotto
```

**Le regole della regione** (il verificatore): l'indice è `u32` o `s32`, e
i due estremi hanno il suo tipo; si calcolano una volta, all'ingresso, e con
il primo ≥ del secondo non si fa nessun giro. Nessun salto entra nel corpo o
ne esce, e nel corpo non c'è `ret`. Un `forall` può stare in un altro, fino
a quattro livelli **in una funzione**: è una regola dell'IR. Attraverso le
chiamate i livelli li conta l'interprete, mentre esegue, e il tetto è suo,
sedici (§3.144): un limite dello strumento, non del linguaggio. Nessun
temporaneo entra nella regione o ne esce.

**Le variabili del giro** (§3.143, chiesto dall'utente: «una variabile
definita nel blocco dove esiste il forall»). L'indice lo dichiara il
`forall`, e le `var` scritte subito dopo il `forall` sono anch'esse del
giro: ogni giro ha le sue, come una variabile dichiarata dentro il blocco di
un `for` del C, e dopo l'`endforall` non esistono. Il contrasto, con `x =
a[i]` nel corpo di `forall i: u32 in [0, 2)`:

```
x della funzione   una copia sola. Sulla CPU scalare il giro 0 scrive 5 e
                   lo legge, poi il giro 1 scrive 9. Su quella vettoriale
                   i due giri sono due corsie sulla stessa x: vince
                   l'ultima, e il giro 0 legge 9. Nel corpo non si scrive
x del giro         una copia per giro: sulla CPU vettoriale una corsia,
                   come un temporaneo. Nel corpo si scrive, anche in due
                   punti, anche in un ciclo interno
```

Quindi: **nel corpo si scrivono solo le variabili del suo giro**; quelle
della funzione e quelle del giro di un `forall` esterno sono condivise fra i
giri, e si leggono soltanto. Senza questa regola un `s = s + x[i]` su una
variabile della funzione passerebbe per `forall`, e nei due ordini darebbe
gli stessi numeri (gli interi esatti commutano), ma un backend vettoriale lo
sbaglierebbe. Una variabile del giro **si legge solo dopo essere stata
scritta nello stesso giro**, su ogni cammino: altrimenti leggerebbe ciò che
ha lasciato il giro prima, ed è il controllo dei temporanei. Una variabile
nuova non ne nasconde una che si vede (come la regola di VC sui nomi).

**Le due forme del C** (l'utente). Diventano lo stesso `forall`; cambia ciò
che viene dopo:

```
uint32 i = 0u;                       forall k: u32 in [0, 8)
for (i = 0u; i < 8u; i++) { ... }      ...   (ogni i del C e' k)
                                     endforall
                                     i = 8   (il valore del C dopo il ciclo)

for (uint32 i = 0u; i < 8u; i++)     forall i: u32 in [0, 8)
{ ... }                                ...
                                     endforall   (dopo, i non esiste)
```

Il valore dopo il ciclo lo scrive chi produce il `forall` (con estremi
variabili: `a`, e `b` se `a < b`), e solo se il programma lo legge; in
OpenMP è `lastprivate` (a memoria). Col passo 11, un indice `uint8` chiederà
di dimostrare che non trabocca: `for (i = 0u; i < 300u; i++)` con `uint8 i`
non finisce mai, e come `forall` farebbe 300 giri.

**Gli estremi sono variabili o costanti** (§3.142): il ciclo del passo
`forall -> ciclo` rilegge `b` a ogni giro, e una variabile che il corpo non
scrive vale sempre quanto all'ingresso; un temporaneo vivrebbe attraverso
il salto all'indietro, e il backend gli toglierebbe il registro all'ultima
riga che lo legge nell'ordine del testo. L'indice negli estremi non si vede:
nasce dopo. *Rimandato al passo 11* (l'utente, 1° gennaio 2027): l'altra
strada ammette un temporaneo, e il passo copia `b` in una variabile sua
(`forall.6 = t3` prima di `i = a`). Il vincolo è solo del ciclo:
l'interprete e il backend vettoriale leggono gli estremi una volta. Chi
scrive il `forall` porterebbe fuori l'estremo ricalcolato dal `for` del C
(`i < n - 1u`) in un temporaneo, com'è naturale. Il costo è lo stesso
registro, solo creato dal passo invece che da chi scrive. Si decide col
passo 11, quando c'è chi produce il `forall`: allargare dopo non rompe
nessun IR valido oggi, stringere sì.

**Il controllo degli accessi** (deciso il 1° gennaio 2027, §3.140; il 29/12
si era detto «in avanti e all'indietro»). Durante un `forall` l'interprete
ricorda, per ogni parola di memoria, quale giro l'ha scritta e quale l'ha
letta; se un giro scrive ciò che un altro ha letto o scritto, o legge ciò
che un altro ha scritto, si ferma e dice dove:

```
tests/vc/ir/pool_fill.ir:31: esegui-ir: forall della riga 66: il giro k=1
legge testa+8, scritto dal giro k=0 (il caso tests/vc/ir/pool_fill_forall.casi:1:
riempi_forall())
```

I due ordini non bastavano: il contatore qui sopra dà lo stesso numero in
avanti e all'indietro. Il controllo degli accessi li comprende: nel corpo
non si scrivono variabili, quindi un numero che cambia con l'ordine passa
da una parola scritta da un giro e toccata da un altro. Le chiamate contano
come il giro che le fa. Il giro è il valore dell'indice, col suo nome come
nella traccia (§3.144): con `j` da −2 il messaggio dice `il giro j=-1`, non
«il giro 1». Con un `forall`
dentro un altro il controllo è per livello: i giri di quello interno fra
loro, dentro un giro di quello esterno, e i giri di quello esterno fra loro.
La tabella ricorda al più 8192 parole per `forall` (il messaggio sopra è
quello vero, §3.144). Il predecessore è il test LRPD (Rauchwerger e
Padua, 1995, a memoria), gli array ombra a runtime.

**Perché sulla CPU scalare.** Qui un `forall` falso non fa danni: diventa un
ciclo in avanti, e i numeri sono quelli del C. Ma il primo a scrivere
`forall` sarà il passo 11, su questo ramo, prima di ogni backend
vettoriale: senza il controllo dell'interprete un suo errore si vedrebbe
mesi dopo, lontano dal passo che l'ha introdotto, quando lo stesso IR (uno
solo per tutte le CPU) arriva al backend vettoriale.

**Niente tipo vettore** (`<64 x f32>` di LLVM): metterebbe `VLMAX` nell'IR,
e il programma non lo vede (`setvl` satura apposta, `docs/manual.md` su
`master`). LLVM l'ha pagato con SVE e RVV, aggiungendo i vettori
«scalabili» (a memoria). Il corpo per elemento lascia la larghezza al
backend, come quella dei registri.

**Le riduzioni sono istruzioni**, perché sui float l'ordine cambia il
risultato. `vredsum` di `vcpu_sim` è un albero di ⌈log₂VL⌉ livelli, e con
lo strip-mining le somme parziali dipendono da `VLMAX`:

```
reduce.fadd ordinata   il risultato del ciclo in sequenza: il backend
                       vettoriale non usa vredsum
reduce.fadd libera     un risultato fra quelli dei vari ordini: usa
                       vredsum; i numeri dipendono dalla macchina, e
                       l'oracolo NumPy ha una tolleranza
reduce.add (interi)    una sola: con l'aritmetica esatta l'ordine non conta
```

Quale delle due è `sum(x[:])` lo decide il linguaggio vettoriale, non
l'IR. Il lato sinistro che si sovrappone al destro (`x[1:] = x[:-1]`) è
dell'abbassamento: una copia prima, o il linguaggio lo vieta.

**Chi scrive il `forall`: il compilatore**, mai il programmatore (la regola
del 28/12, qui sopra). Il kernel ne ha uno: `sched_init` (`scheduler.vasm`)
chiama `queue_init` su ognuno degli otto PCB e azzera `preempted`, e ogni
giro tocca solo il suo PCB. `pool_fill` invece è un ciclo: ogni giro
accoda alla stessa testa e legge la coda e il contatore lasciati dal giro
prima; all'indietro la lista uscirebbe rovesciata, e `buf_alloc`
consegnerebbe i blocchi in un altro ordine. Scritto per sbaglio come
`forall`, il controllo degli accessi lo ferma al giro 1, sulla testa.

**Il compilatore a più passi** (l'utente: «sono d'accordissimo»). Fra
l'abbassamento e il backend, passi che prendono un IR e ne danno un altro,
ognuno piccolo; dopo ognuno il verificatore, e l'interprete può eseguire
l'IR fra un passo e l'altro: un difetto si vede nel passo che l'ha
introdotto, non in fondo. È la validazione della traduzione (Pnueli, 1998)
fatta passo per passo; il predecessore è Alive2 (Lopes e altri, 2021, a
memoria), che controlla i passi di LLVM. Per `sched_init` i passi sono
due: il primo calcola cosa scrive ogni funzione («`queue_init` scrive solo
dentro l'oggetto che riceve»), il secondo vede che ogni giro passa un PCB
diverso e scrive il `forall`. Quali passi e in che ordine, col passo 11.

**Il primo passo guarda dentro le funzioni chiamate** (l'utente). È
l'analisi interprocedurale, e il pezzo che serve è il riassunto
*mod/ref*: per ogni funzione, cosa scrive e cosa legge (Banning 1979,
Cooper e Kennedy; oggi `ipa-modref` di `gcc` e `FunctionAttrs` di LLVM, a
memoria). Deciso parlando, il 29/12:

```
un riassunto      vc compila un file alla volta (sched_init e queue_init
per modulo        stanno in due moduli): compilando un modulo scrive,
                  accanto al .vo, il riassunto di ogni sua funzione, e
                  compilando un chiamante lo legge. La toolchain resta un
                  file alla volta (come i riassunti di ThinLTO)
l'assembly        una routine in assembly SCRIVE TUTTO: nessun riassunto
scrive tutto      scritto a mano, perche' nessuno lo potrebbe controllare.
                  Finche' queue_init e' in assembly, sched_init non ha il
                  forall: piu' lento, non sbagliato. Il problema sparisce
                  man mano che il kernel passa a VC
```

Il riassunto dice dove, non solo se: `queue_init(&pcb[i])` scrive
[argomento, argomento + 12), una `HEAD`, dentro un `PCB` da 16; il passo
del ciclo vede che 12 ≤ 16 e che un giro non tocca il PCB del giro dopo.
**L'interprete lo controlla**: durante una chiamata confronta ogni `store`
col riassunto della funzione, e si ferma se scrive fuori. Con i giri del
`forall` in avanti e all'indietro, sono due controlli che non dipendono da
un backend.

**Lo scopo dell'ottimizzatore: l'analisi delle dipendenze** (l'utente,
29/12: «un ottimizzatore che è in grado di analizzare se i dati elaborati
da una funzione sono dipendenti fra loro, per capire se, nel caso di CPU
vettoriali, è possibile ottimizzare gli accessi»). I predecessori, a
memoria: Kuck a Illinois negli anni '70 (Parafrase), Allen e Kennedy a
Rice negli anni '80 (*Optimizing Compilers for Modern Architectures*,
2001), i test sugli indici (del MCD, di Banerjee), l'Omega test di Pugh
(1991), il modello poliedrico. Due metà: il riassunto per modulo, qui
sopra (la funzione chiamata tocca questi dati?), e le dipendenze fra i
giri di un ciclo, che confrontano gli indirizzi di due giri diversi:

```
nessuna dipendenza   y[i] = a*x[i] + y[i]: il forall
a distanza d         x[i+4] = x[i] + 1: il giro i scrive cio' che il
                     giro i+4 legge. Si vettorizza con VL <= 4:
                     l'annotazione "al massimo d per volta", naturale
                     per una macchina col setvl
una riduzione        s = s + x[i]: una dipendenza vera ma riconosciuta,
                     e diventa la reduce (ordinata o libera)
non si sa            il ciclo resta in sequenza
```

Per ogni accesso, il modo: passo uguale all'elemento (`vload`), un altro
passo costante (`vload` con lo stride), un indice letto da un array
(`x[idx[i]]`, `vloadx`). Ogni risultato è un'annotazione: il `forall`, la
distanza, il modo di accedere; e l'interprete li controlla come il
`forall`.

**Il punto difficile in C sono i puntatori**: con due parametri `T* a` e
`T* b` non si sa se si sovrappongono, ed è per questo che il C ha
`restrict`. In VC le regole aiutano: gli array sono solo globali,
l'aritmetica dei puntatori sono solo gli indici, due array globali diversi
non si sovrappongono mai. Per i parametri, due strade, nessuna chiede
niente a chi scrive: il chiamante visibile (il riassunto del modulo dice
cosa passa), o il *versioning* come in `gcc` (un ciclo vettoriale e uno
in sequenza, e un controllo all'ingresso sceglie guardando se `a` e `b` si
sovrappongono davvero).

**Serve anche alla CPU scalare**, per non rileggere: in
`sched_ready_above` un `pcb[i].count` letto una volta resta in un registro
solo se nessuna scrittura in mezzo lo tocca. È la stessa analisi con un
guadagno più piccolo, e il passo 11 la prova su questo ramo, con
l'oracolo, prima che esista un backend vettoriale.

### Deciso il 27/12: `vc` è scritto in C

Come l'assemblatore e il linker (`src/`): la stessa build CMake, gli stessi
test con `ctest`, lo stesso UBSan. Non in VC: un compilatore ha bisogno di
stringhe, di memoria dinamica e di ricorsione, cioè di tutto ciò che la
sezione 4.2 lascia fuori.

### Deciso il 27/12: la convenzione di chiamata

Oggi non ce n'è una sola. Ogni routine del kernel dichiara a mano in quali
registri vuole gli argomenti e quali sporca (`queue_api.vinc`), e alcune
restituiscono in r2 o r3. Un compilatore ne ha bisogno di una fissa.
**Deciso**, in linea con l'uso di oggi:

```
r1..r4     gli argomenti, nell'ordine
r1         il valore di ritorno
r1..r9     del chiamante: una chiamata li puo' sporcare
r10..r13   del chiamato: chi li usa li salva (lo fa gia' pool_fill)
r14        lo stack (sp), r15 l'indirizzo di ritorno (ra), r0 zero
```

### Deciso il 27/12, col quinto passo: la casa delle variabili e il frame

Ogni variabile ha una **casa fissa** per tutta la funzione (§3.130):

```
una foglia     i parametri restano in r1..r4; le locali, nell'ordine in
               cui nascono, in r5..r7, poi in r10..r13, poi nelle celle
chi chiama     tutte le variabili, prima i parametri, in r10..r13 e poi
               nelle celle; all'ingresso i parametri lasciano r1..r4
i temporanei   r5..r9 liberi; non attraversano mai una chiamata
```

Il frame, 8 byte per voce (`sd`, `ld`): r15 se la funzione chiama, i
r10..r13 usati, le celle. Ogni `return` rimette i registri e chiude il
frame. La misura è scritta in un commento nel `.vasm`. La casa si sceglie
per ordine di nascita, non per uso: un limite, da misurare.

### Deciso il 27/12: gli adattatori verso il kernel in assembly

`semaphore` in VC (sezione 9) chiama routine in assembly che **non**
seguono questa convenzione: `queue_peek` e `dequeue_head_nc` restituiscono
in r2, `irq_save` in r5. Due strade:

- **riscrivere** quelle routine con la convenzione nuova: si toccano tutti i
  loro chiamanti in assembly;
- **un adattatore `.vasm` per ognuna**: tre o quattro istruzioni che
  spostano i registri. L'assembly di oggi non cambia.

**Si fanno gli adattatori.** Si misurano (qualche ciclo per chiamata), e
spariscono quando il chiamante e il chiamato sono tutti e due in VC.

---

## 9. Il traguardo, e i debiti

**Il primo traguardo (§3.109): `semaphore` in VC.** `sem_init`,
`sem_wait` e `sem_post` scritti in VC, compilati da `vc`, linkati col
resto del kernel in assembly. `test_semaphore` deve dare **gli stessi
`dumps`**. Poi si misura, con gli strumenti di `misure/`: quanti cicli
costa il VC contro l'assembly scritto a mano.

È il servizio giusto per partire perché tocca quasi tutto l'elenco della
sezione 4: una struttura che contiene una lista, un contatore con segno, un
confronto fra puntatori (la coda ordinata per priorità), la sezione
critica con `irq_save`/`irq_restore`, e la chiamata a `task_block`.

**La strada fino al semaforo (28/12, §3.131).** Dopo il sesto passo (le
strutture e i puntatori), nell'ordine:

```
7  gli array: a[i], &a[i], il < fra puntatori, il for, x++ e x--
   (p++ rimandato, 4.3c)
7b l'IR esatto e verificabile (deciso il 29/12, sezione 8), tre
   commit:
   1. l'IR esatto (wrap, i tipi, i confronti senza segno nel nome:
      il .vasm resta identico byte per byte su tutti i test);
   2. il verificatore, l'interprete e la terza colonna dell'oracolo;
   3. il lettore dell'IR e il forall (29/12, sera), diviso in due il
      1° gennaio 2027 (§3.140). Nessun programma VC produce il forall
      prima del passo 11, e senza il lettore nessun test lo vedrebbe.
      Nessuno dei due tocca il .vasm di un programma VC:
      3a. il lettore: vc x.ir, le righe global ed extern, il tipo del
          temporaneo nel testo (t1: s33 = ...), il confronto fra due
          costanti calcolato dall'abbassamento. I test: il giro
          (.c -> .ir -> .ir, lo stesso testo e lo stesso .vasm) sui
          sorgenti di tests/vc, e i casi negativi del verificatore
          scritti in IR (il mutante N5 di §3.139 diventa rosso);
      3b. il forall: la regione (niente salti verso fuori, niente
          return, nessuna variabile scritta nel corpo, annidata fino
          a quattro livelli; solo interi, le reduce col passo 11), il
          controllo degli accessi nell'interprete, il passo forall ->
          ciclo prima del backend. I test scritti in IR: sched_init
          con queue_init (un forall vero: 8 PCB ben formati, con
          l'interprete e su vcpu_sim) e pool_fill scritto come forall
          (falso: ferma l'interprete); i mutanti come sempre. Fatto
          in tre commit (§3.141-§3.143): la traccia leggibile, il
          forall, le variabili del giro
8a le locali sullo stack: la locale struttura, la copia intera, &m
   (4.9). In due commit: l'IR (local, addrlocal, copy; fatto, §3.145),
   poi il C (fatto, §3.146)
8b la locale static (4.9; fatto, §3.147)
8c il tipo nel blocco, { 0 } per le locali struttura, MISRA 2.7 in vc
   con (void)p; (4.9, 29/12; fatto, §3.148)
9  il preprocessore (#include, #define delle costanti) e l'header che
   genera i .vinc (sezione 6)
10 gli adattatori e semaphore
11 l'ottimizzatore dei cicli, nell'IR (DECISO il 28/12, §3.134): i
   fatti della sezione 8 (le induzioni, gli indirizzi affini), poi
   l'indirizzo calcolato una volta per giro, la riduzione di forza,
   l'eliminazione di i quando serve solo da indice. Misurato su
   sched_ready_above e sched_scan scritti a indice contro l'assembly.
   Allargato il 29/12 (deciso, sezione 8): il compilatore a piu'
   passi, il riassunto mod/ref per modulo (l'assembly scrive tutto),
   l'analisi delle dipendenze (forall, distanza, modo di accedere),
   che sulla CPU scalare serve a non rileggere. Da decidere qui (§3.142):
   se un estremo del forall puo' essere un temporaneo, copiato dal
   passo forall -> ciclo in una variabile sua (sezione 8, "Le regole
   della regione")
```

**Perché il passo 11 non aspetta la misura di `semaphore`.** La regola era
«nessuna ottimizzazione finché non si misura», e la misura prevista era
quella di `semaphore`. Ma `semaphore` non ha array: `sem_wait` scorre una
lista, e quella misura non vedrebbe mai il costo degli indici. Il costo
c'è già misurato (§3.133): `sched_ready_above` scritta a indice fa 23
istruzioni per livello, l'assembly 7. Il passo 11 va prima del primo codice
del kernel che scandisce un array: lo scheduler, `tmo_vector`, il pool.

Dopo `semaphore`, quando un programma li chiede: i tipi stretti e il
`boolean` in memoria (con `.byte` e `.align` nell'assemblatore), gli
inizializzatori designati (`super_tcb`). I parametri d'uscita, che qui
stavano dal 28/12, li rende usabili `&m` nel passo 8a.

**Dopo**, nell'ordine: gli altri servizi (`wait`, `mutex`, la mailbox), poi
`generic/` (le code, il pool, i timeout), poi gli algoritmi dello
scheduler. Ogni passo con i suoi `dumps` uguali.

**I debiti (§3.118, punto 18), riletti dopo §3.119:**

```
b  la finestra «dov'e'» contro    passa alla linea VETTORIALE: l'altimetro
   «a priori» di DECIDI           sul ramo scalare non c'e' (§3.122). Un
                                  test di DECIDI quando l'altimetro passa
                                  al suo linguaggio
c  il kernel sulla CPU 1          resta, ed e' della Pico: il secondo core
                                  avra' comunque la sua istanza dello
                                  scheduler
```

(Il debito «a», il segno del Barker, era già coperto: chiuso in §3.118.)
