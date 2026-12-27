# L'interfaccia fra una CPU e il SoC

> Scritto il 27/12/2026 (§3.121), **dal codice com'è** al commit `1ac4b8c`:
> nessuna riga di codice cambiata. È il contratto che oggi esiste senza
> essere scritto. Serve all'architettura di §3.119: la CPU vettoriale dovrà
> rispettare lo stesso contratto, e un giorno un blocco (una CPU, o il SoC)
> potrà diventare un processo a parte, o il suo VHDL in GHDL.

---

## 1. Le due parti

```
la CPU (il core)   src/vcpu.c, include/vcpu.h
                   decodifica ed esegue UNA istruzione; prende una trap.
                   Non sa chi la fa avanzare, ne' chi le manda le trap.

il SoC (la scheda) src/machine.c, include/machine.h, src/devices.c,
                   include/devices.h
                   il clock, la RAM, il bus, i dispositivi, il ciclo
                   principale. Decide QUALE CPU avanza e QUANDO.
```

Il SoC comanda, la CPU esegue. Il program counter di ogni CPU avanza solo
quando il SoC chiama `vcpu_step`.

Un precedente in casa: il **mondo** (`mondo.h`, §3.84) è già un processo
Linux separato, in *lockstep*: il simulatore domanda, aspetta la risposta e
va avanti, e il tempo è del simulatore. È il modello per un SoC o una CPU in
un processo a parte (sezione 8).

---

## 2. Dal SoC alla CPU: due chiamate

```
vcpu_step(cpu, in)    UNA istruzione: pc avanti, il costo sul conto dei
                      cicli (cpu->cycles), i bit sporchi (VDIRTY, FDIRTY),
                      l'esecuzione. L'istruzione la fornisce il SoC:
                      in = &cpu->prog[cpu->pc]
vcpu_trap(cpu, cause) prende una trap: epc = pc, epsw = psw, IE giu',
                      trap_depth + 1, cause, pc = handler
```

**Il programma non sta sul bus.** Le istruzioni sono in `cpu->prog`, un
vettore a parte che il SoC consegna con `machine_load`; la RAM contiene solo
dati. È una macchina *Harvard*: nessuna istruzione si legge con una load, e
nessuna store la può cambiare.

---

## 3. Dalla CPU al SoC: il bus

Ogni accesso della CPU alla memoria o a un dispositivo passa da qui
(`machine.h`). La CPU non sa cosa c'è a un indirizzo. I registri dei
dispositivi sono a 32 bit: li tocca solo una load o una store a 32 bit
intera.

| chiamata | istruzioni | larghezza |
|---|---|---|
| `machine_load32` / `machine_store32` | `lw` / `sw` | 32 bit, RAM e MMIO |
| `machine_load64` / `machine_store64` | `ld` / `sd` | 64 bit; nell'MMIO bus fault |
| `machine_load_stretto` / `machine_store_stretto` | `lb lbu lh lhu` / `sb sh` | 8 e 16 bit; nell'MMIO bus fault. `lwu` passa da `machine_load32`, quindi legge anche l'MMIO |
| `machine_loadf` / `machine_storef` | `flw` / `fsw`, e **ogni corsia** di `vload` `vstore` `vloadx` `vstorex` | 32 bit float, solo RAM: nell'MMIO bus fault |
| `machine_mark` | `mark` | un canale del marcatore |
| `machine_div_zero` | `div rem divu remu` col divisore zero | — |

Le corsie vettoriali passano dal bus **una per una**: il SoC vede ogni
elemento di un `vload` come un accesso a sé. Una CPU vettoriale userebbe lo
stesso contratto.

---

## 4. Il tempo

```
il tempo di una CPU   machine_now = cpu->cycles * clock.div_cpu, in tick
                      del clock master. Ogni CPU ha il suo conto.
chi avanza            la CPU PIU' INDIETRO nel tempo; a pari istante la
                      CPU 0 (un arbitro a priorita' fissa, §3.79)
prima di avanzarla    i dispositivi arrivano al suo istante (tastiera, TX,
                      ADC e la sua DMA), poi le sue interruzioni, poi UNA
                      sua istruzione
```

Siccome avanza sempre la più indietro, il tempo dei dispositivi non torna
mai indietro.

**Dichiarato** (`machine.c:655`): un'istruzione lunga si esegue tutta quando
parte, quindi l'altra CPU ne vede gli effetti in memoria fino a una durata
d'istruzione **prima** del vero. La contesa del bus non si modella.

---

## 5. Le interruzioni

Si consegnano **al confine d'istruzione**, al massimo **una per passo**:
dopo una trap il SoC sceglie di nuovo la CPU. L'ordine, per ogni CPU:

```
1  i comparatori di QUESTA CPU   se IE; il canale 0 e' il battito
2  il timer di QUESTA CPU        se IE (settimer)
3  la tastiera                   se IE e se il distributore (INTD) la manda
                                 a questa CPU
4  la mailbox di QUESTA CPU      se IE; resta alzata finche' la FIFO non e'
                                 vuota
```

Tastiera e mailbox sono **a livello**: un'ISR che torna senza aver servito
il dispositivo ritrova subito la trap. La richiesta del timer si alza anche
a interrupt chiusi (`timer_pending`), e la trap arriva quando IE si riapre.

---

## 6. La mappa della memoria, vista da una CPU

```
0x000000 .. 0x0FFFFF   la RAM LOCALE di questa CPU (MEM_SIZE, 1 MiB)
0x100000 .. 0x100FFF   MMIO (MMIO_BASE, 4 KiB)
0x200000 .. 0x20FFFF   la RAM CONDIVISA (SHARED_BASE, 64 KiB)
0x300000 ..            la finestra dell'ADC (ADC_BUF), sola lettura
```

Nell'MMIO alcuni dispositivi sono **uno per CPU agli stessi indirizzi**
(*banked*), altri **uno solo per tutte**:

| uno per CPU | uno solo |
|---|---|
| i comparatori (`CMP_BASE`) | la tastiera (`KBD_DATA`) |
| la mailbox: la FIFO d'ingresso e l'interrupt; si scrive in quella dell'altra | l'ADC (`ADC_ADDR`) con la sua DMA nella RAM condivisa |
| il marcatore (`MARK_BASE`) | il trasmettitore (TX) |
| il timer (`settimer`, un'istruzione, non MMIO) | il distributore degli interrupt (INTD) |
| | lo spinlock hardware (`HWLOCK_BASE`, 8 lock) |
| | l'orologio (`CLOCK_MS`, `CLOCK_CYCLES`) |

---

## 7. I guasti

```
un indirizzo fuori dalla memoria   bus fault: il SoC lo dice, ferma TUTTE le
                                   CPU, codice d'uscita 3
la divisione intera per zero       ferma tutte le CPU, codice d'uscita 4
un'istruzione vettoriale su una    ferma tutte le CPU, codice d'uscita 5
CPU senza unita' vettoriale        (§3.123: ogni CPU ha l'unita' solo se
                                   gliela si da', VCpu.vettoriale; nel ramo
                                   scalare il default e' senza)
il mondo morto o che risponde male ferma tutte le CPU, codice d'uscita 1
```

Il primo guasto vince, e si dice una volta sola.

---

## 8. Dove il confine perde, oggi

Il contratto delle sezioni 2–7 non è ancora pulito. Il SoC legge e scrive
**dentro** la struttura della CPU (`VCpu`) in sei punti. Nello stesso
processo non fa danno; prima di separare i processi, o di attaccare un
blocco in VHDL, ognuno va trasformato in un segnale o in un messaggio.

| il SoC tocca | dove | cosa diventerebbe |
|---|---|---|
| `cpu->psw & PSW_IE` | il ciclo principale, prima di ogni consegna | una linea «IE» della CPU verso il SoC |
| `cpu->timer_*` (periodo, scadenza, richiesta) | il timer è della CPU, ma lo arbitra il SoC | il timer tutto dentro la CPU, oppure tutto nel SoC come i comparatori |
| `cpu->halted`, `pc`, `prog_len` | `cpu_runnable`, e `ferma_tutte` che le ferma | una linea «ferma» e uno stato «ferma/viva» |
| `cpu->cycles` | `machine_now` | la risposta di `vcpu_step`: quanti cicli è costata |
| `cpu->mark_current`, `trap_depth`, `tag` | il marcatore e la traccia | strumentazione: fuori dal contratto del ferro |
| `cpu->pc`, i registri | la traccia e il debugger | strumentazione, come sopra |

Due cose che il codice fa e che vanno sapute:
- un **load MMIO da un registro che non esiste** stampa un errore e torna 0;
  uno **store su un registro di sola lettura** stampa e prosegue. Non è un
  bus fault (`machine.c:129`, `machine.c:183`);
- l'**istruzione** non passa dal bus (sezione 2): un SoC in un altro processo
  non vede le fetch.

---

## 9. Verso più processi (non ora)

Il costo, stimato il 27/12 a occhio in **6–10 sessioni**:

- ogni chiamata della sezione 3 verso la RAM condivisa o l'MMIO diventa un
  messaggio; la RAM condivisa in memoria condivisa di Linux;
- oggi il SoC fa avanzare le CPU **un'istruzione alla volta**: fra processi
  è un andata e ritorno per istruzione, troppo lento. Servono i *tratti di
  N cicli* di §3.119, e i tempi fra le due CPU cambiano: i test che ne
  dipendono (il seqlock di MSG, il ping-pong, le scene) vanno rivisti;
- `ctest`, la traccia, il marcatore e il debugger lanciano e leggono un
  processo solo.

Va fatto quando un blocco deve diventare il suo VHDL in GHDL. Prima, la
sezione 8.
