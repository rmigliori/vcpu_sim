/* Una costante senza u sta in sint32 (deciso il 27/12, §3.128; MISRA 7.2). */
uint32 f(void)
{
  return 0x80000000;
}
