/* La definizione combacia con la dichiarazione (deciso il 27/12, §3.130;
 * MISRA 8.3): stessi tipi, stessi nomi. */
uint32 g(uint32 x);

uint32 g(sint32 x)
{
  return (uint32)x;
}
