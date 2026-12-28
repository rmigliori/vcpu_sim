/* Un parametro si scrive T* a, non T a[] (28/12/2026, §3.133). Deve compilare MALE. */
typedef struct LINK
{
  struct LINK* fwd;
} LINK;
void f(uint32 a[]);
