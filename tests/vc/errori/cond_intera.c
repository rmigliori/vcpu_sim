/* La condizione di un if dev'essere boolean (docs/proposta-vc.md, sezione 3). */
uint32 f(uint32 n)
{
  if (n) {
    return 1u;
  }
  return 0u;
}
