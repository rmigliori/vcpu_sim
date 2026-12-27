/* I due operandi di un confronto hanno lo stesso tipo (deciso il 27/12,
 * §3.128; MISRA 10.4). */
boolean f(sint32 s)
{
  return s < 1u;
}
