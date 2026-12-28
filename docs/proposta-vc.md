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
le locali      la locale struttura, il tipo in un blocco, la copia
               intera, &locale: col passo delle locali in memoria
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

**Aggiunte scrivendo il codice (§3.133), da guardare:**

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
8  le locali in memoria: la locale struttura, il tipo in un blocco, la
   copia intera, &locale
9  il preprocessore (#include, #define delle costanti) e l'header che
   genera i .vinc (sezione 6)
10 gli adattatori e semaphore
11 l'ottimizzatore dei cicli, nell'IR (DECISO il 28/12, §3.134): i
   fatti della sezione 8 (le induzioni, gli indirizzi affini), poi
   l'indirizzo calcolato una volta per giro, la riduzione di forza,
   l'eliminazione di i quando serve solo da indice. Misurato su
   sched_ready_above e sched_scan scritti a indice contro l'assembly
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
inizializzatori designati (`super_tcb`), i parametri d'uscita.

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
