#ifndef MACHINE_H
#define MACHINE_H

// ---------------------------------------------------------------------------
//  machine.h — LA SCHEDA: il clock, la memoria, il bus, le CPU e i device
//  (29/09/2026, la ristrutturazione pura)
//
//  Fino al 29/09 la macchina era la CPU: la memoria, i device e il tempo
//  stavano dentro VCpu, e il tempo della macchina ERA il conto dei cicli della
//  CPU. E' la prima tappa verso una macchina a piu' CPU (AMP, decisa il 29/09):
//  con due CPU il tempo non puo' appartenere a una di loro, e una periferica
//  non e' di nessuna. Questa tappa cambia la FORMA e non il comportamento: con
//  una CPU e i divisori a 1 ogni corsa e' identica al ciclo a quella di prima,
//  e lo prova il confronto delle tracce --trace su tutti i programmi.
//
//  --- IL CLOCK: un master, e un divisore INTERO per dominio ---
//  Come l'albero di clock di un chip vero: un oscillatore e dei prescaler. Il
//  tempo della macchina e' il conto dei tick master, e ogni dominio lo vede
//  attraverso il suo divisore. Solo interi, quindi tutto resta esatto e
//  deterministico; due frequenze non multiple vogliono un master multiplo
//  comune, come farebbe un PLL. I domini sono SINCRONI -- tutti dallo stesso
//  master, in fase all'accensione -- e i problemi di clock domain crossing di
//  due oscillatori indipendenti qui non esistono: e' una semplificazione.
//
//  Il clock NON genera eventi e non e' un processo: il tempo simulato si
//  calcola, non scorre. Il ciclo principale porta i device fino all'istante
//  della CPU e poi la fa avanzare di un'istruzione (machine.c).
// ---------------------------------------------------------------------------

#include "vcpu.h"
#include "devices.h"
#include "mondo.h"

// Due CPU, asimmetriche (§3.79): ognuna col suo programma e la sua RAM
// locale. Con un programma solo la CPU 1 resta ferma, e la macchina e'
// identica al ciclo a quella di una CPU sola.
#define NUM_CPU 2

typedef struct VClock
{
  uint64_t hz;          // il master: CPU_HZ all'accensione
  uint64_t div_cpu;     // tick master per ciclo di CPU
  uint64_t div_periph;  // tick master per tick periferiche (ADC_PERIOD)
  uint64_t div_ms;      // tick master per millisecondo (CLOCK_MS, comparatori)
} VClock;

// Cosa e' della scheda e cosa e' per CPU (§3.79): tutto e' sul bus e visibile
// da tutte le CPU; i comparatori, la mailbox e il marcatore esistono una volta
// per CPU agli stessi indirizzi (banked), tastiera e ADC sono uno solo, coi
// loro interrupt alla CPU 0.
typedef struct VMachine
{
  VClock   clock;
  VCpu     cpu[NUM_CPU];
  uint8_t  ram[NUM_CPU][MEM_SIZE];   // la RAM LOCALE di ogni CPU, da 0
  uint8_t  shared[SHARED_SIZE];      // la RAM CONDIVISA, da SHARED_BASE
  VCmp     cmp[NUM_CPU];
  VMbox    mbox[NUM_CPU];
  VMarker  marker[NUM_CPU];
  VHwLock  hwlock;
  VIntd    intd;                     // dove vanno le linee condivise
  VKbd     kbd;                      // la sua linea: dove dice intd
  VAdc     adc;                      // DMA solo nella RAM condivisa
  VTx      tx;                       // e il trasmettitore che lo acceca
  VMondo   mondo;                    // fuori dalla scheda: --eco-cmd (§3.84)
  int      ncpu;                     // quante CPU hanno un programma
  int      guasto;                   // 0, o il codice d'uscita: si ferma tutto
                                     // (3 bus fault, 4 divisione per zero,
                                     // 5 vettoriale senza unita', §3.123)
} VMachine;

// Azzera tutto, collega le CPU alla scheda, e accende il clock: master a
// CPU_HZ, CPU e periferiche a divisore 1, i millisecondi a CPU_HZ/1000. Le
// CPU nascono FERME: si accende solo chi riceve un programma.
void machine_init(VMachine* m);

// Il programma della CPU `id`: la accende, e dal secondo in poi mette il
// prefisso [cpuN] sulle righe di TUTTE. I dati il chiamante li ha gia'
// scritti in m->ram[id].
void machine_load(VMachine* m, int id, const Instr* prog, int prog_len, int64_t entry);

// Il tempo di una CPU in tick master: i suoi cicli per il suo divisore.
uint64_t machine_now(const VMachine* m, const VCpu* cpu);

// --- il bus: ogni accesso di una CPU alla memoria o ai device passa di qui --
int32_t machine_load32(VMachine* m, VCpu* cpu, int64_t addr);
void    machine_store32(VMachine* m, VCpu* cpu, int64_t addr, int32_t value);
int64_t machine_load64(VMachine* m, VCpu* cpu, int64_t addr);    // ld/sd (§3.106)
void    machine_store64(VMachine* m, VCpu* cpu, int64_t addr, int64_t value);
// lb lbu lh lhu (n = 1, 2) e lwu (n = 4, senza segno) (§3.112)
int64_t machine_load_stretto(VMachine* m, VCpu* cpu, int64_t addr, int n, int con_segno);
// sb sh (n = 1, 2): gli n byte bassi di value
void    machine_store_stretto(VMachine* m, VCpu* cpu, int64_t addr, int n, int64_t value);
float   machine_loadf(const VMachine* m, const VCpu* cpu, int64_t addr);
void    machine_storef(VMachine* m, const VCpu* cpu, int64_t addr, float value);

// div o rem con divisore zero: il quoziente non esiste, la scheda si ferma
// col codice d'uscita 4 (§3.111). `cosa` e' il mnemonico.
void    machine_div_zero(VMachine* m, const VCpu* cpu, const char* cosa);

// Un'istruzione vettoriale su una CPU senza unita' vettoriale: la scheda si
// ferma col codice d'uscita 5 (§3.123). La chiama vcpu_step PRIMA di avanzare
// pc, quindi l'istruzione e' pc.
void    machine_senza_vettori(VMachine* m, const VCpu* cpu, const Instr* in);

// L'istruzione `mark`: una marca su un porto del marcatore, senza registri.
// Torna 0, o -1 se il porto non e' un canale o e' riservato (la CPU si ferma:
// e' un errore di costruzione del programma).
int     machine_mark(VMachine* m, VCpu* cpu, int64_t port, int32_t value);

// Esegue finche' tutte le CPU accese si sono fermate (halt, o fine del
// programma). Il debugger interattivo vuole una CPU sola.
void    machine_run(VMachine* m, RunMode mode);

#endif // MACHINE_H
