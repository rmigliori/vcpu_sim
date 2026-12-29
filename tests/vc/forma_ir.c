/* tests/vc/forma_ir.c — LA FORMA DELL'IR (29/12/2026, §3.138).
 *
 * Il primo commit del passo 7b: l'IR esatto (docs/proposta-vc.md, sezione
 * 8). Questo file non si esegue: vc --emit-ir lo scrive, e il test
 * vc_forma_ir lo confronta con forma_ir.ir, scritto a mano. Ci sono tutte
 * le 16 istruzioni, i quattro tipi (u32 s32 ptr bool) e i tipi esatti dei
 * temporanei: sub di due u32 da' s33, add u33, mul u64.
 */

typedef struct CELLA
{
  struct CELLA* dopo;
  sint32        valore;
  uint32        peso;
} CELLA;

static CELLA  celle[4];
static uint32 giri;

uint32 differenza(uint32 x, uint32 y)
{
  return x - y;
}

sint32 segno(sint32 a, sint32 b)
{
  if (a < b)
  {
    return a + b;
  }
  return -a;
}

boolean minore(uint32 x, uint32 y)
{
  return x < y;
}

void conta(void)
{
  giri++;
}

sint32 valore_di(uint32 i)
{
  return celle[i].valore;
}

sint32 come_segno(uint32 x)
{
  return (sint32)x;
}

void collega(uint32 i, CELLA* c)
{
  CELLA* prima = celle[i].dopo;
  if (prima == NULL)
  {
    celle[i].dopo = c;
  }
}

uint32 fino_a(uint32 x)
{
  uint32 n = 0u;
  while (minore(n, x))
  {
    n++;
  }
  conta();
  return n;
}
