/* Niente aritmetica su un boolean (sezione 3). */
uint32 f(uint32 n)
{
  boolean ok = n > 3u;
  return ok + 1u;
}
