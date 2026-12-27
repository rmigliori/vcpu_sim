/* La ricorsione non e' VC (docs/proposta-vc.md, 4.2), anche indiretta. */
boolean dispari(uint32 n);

boolean pari(uint32 n)
{
  if (n == 0u) {
    return TRUE;
  }
  boolean d = dispari(n - 1u);
  return d;
}

boolean dispari(uint32 n)
{
  if (n == 0u) {
    return FALSE;
  }
  boolean p = pari(n - 1u);
  return p;
}
