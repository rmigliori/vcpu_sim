/* Si converte solo fra uint32 e sint32: un boolean resta fuori (sezione 3). */
uint32 f(uint32 n)
{
  boolean ok = n > 3u;
  return (uint32)ok;
}
