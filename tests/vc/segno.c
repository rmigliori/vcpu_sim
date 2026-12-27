/* tests/vc/segno.c — SINT32 (27/12/2026, §3.128).
 *
 * Il terzo passo di vc: il secondo tipo intero, le costanti con segno, il
 * meno, le conversioni (uint32) e (sint32), i confronti con segno. Il caso
 * vero e' il contatore CONTABILE del semaforo: disponibili meno in attesa,
 * negativo quando qualcuno aspetta. Lo chiama tests/test_vc_segno.vasm,
 * dove stanno i numeri.
 */

sint32 paga(sint32 risorse)
{
  return risorse - 1;
}

boolean in_attesa(sint32 risorse)
{
  return risorse < 0;
}

sint32 massimo(sint32 a, sint32 b)
{
  if (a > b) {
    return a;
  }
  return b;
}

sint32 opposto(sint32 x)
{
  return -x;
}

uint32 come_uint(sint32 x)
{
  return (uint32)x;
}

sint32 come_sint(uint32 x)
{
  return (sint32)x;
}
