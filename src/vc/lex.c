// ---------------------------------------------------------------------------
//  lex.c — la fase 1 di vc: dal testo ai token (27/12/2026, §3.126).
//
//  I token sono quelli del C, anche dove VC non li accetta ancora: e' il
//  parser a rifiutare, con un messaggio che nomina il costrutto. Cosi' "a+++b"
//  si legge "a ++ + b" come in C, e non "a + + + b".
//
//  Le costanti intere: decimali o esadecimali, con il solo suffisso u. Le
//  ottali sono rifiutate (010 in C vale 8: MISRA 7.1 le vieta per questo), e
//  ogni altro suffisso, o un punto, e' "non ancora in vc".
// ---------------------------------------------------------------------------
#include "vc.h"

#include <string.h>

static int is_alpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_digit(char c)
{
  return c >= '0' && c <= '9';
}

static int hex_val(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Gli operatori di piu' caratteri del C, i piu' lunghi per primi.
static const char* g_punct_long[] = {
  "<<=", ">>=", "...",
  "++", "--", "->", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
  "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "##",
  NULL
};

static Tok* push(TokList* out, TokKind kind, int line)
{
  if (out->count >= VC_MAX_TOK)
  {
    vc_fail(line, "troppi token (il tetto e' %d)", VC_MAX_TOK);
    return NULL;
  }
  Tok* t = &out->tok[out->count++];
  memset(t, 0, sizeof *t);
  t->kind = kind;
  t->line = line;
  return t;
}

// Una costante: s punta alla prima cifra. Restituisce quanti caratteri ha
// letto, o -1.
static int lex_number(const char* s, int line, Tok* t)
{
  const char* p = s;
  uint64_t v = 0;
  int base = 10;
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
  {
    base = 16;
    p += 2;
    if (hex_val(*p) < 0)
      return vc_fail(line, "costante esadecimale senza cifre");
  }
  else if (p[0] == '0' && is_digit(p[1]))
  {
    const char* e = p;
    while (is_digit(*e)) ++e;
    return vc_fail(line, "'%.*s': le costanti ottali non sono VC (in C 010 vale 8)",
                   (int)(e - s), s);
  }
  for (;;)
  {
    int d = (base == 16) ? hex_val(*p) : (is_digit(*p) ? *p - '0' : -1);
    if (d < 0) break;
    if (v > (UINT64_MAX - (uint64_t)d) / (uint64_t)base)
    {
      const char* e = p;
      while (hex_val(*e) >= 0) ++e;
      return vc_fail(line, "'%.*s' non sta in 64 bit", (int)(e - s), s);
    }
    v = v * (uint64_t)base + (uint64_t)d;
    ++p;
  }
  // Il suffisso: solo u. Tutto cio' che si attacca alla costante (1ul, 1.5f,
  // 12abc) si legge intero, per nominarlo nel messaggio.
  const char* e = p;
  while (is_alpha(*e) || is_digit(*e) || *e == '.') ++e;
  if (e - p == 1 && (*p == 'u' || *p == 'U'))
    t->has_u = 1;
  else if (e > p)
    return vc_fail(line, "'%.*s': non ancora in vc (una costante intera e' "
                   "decimale o esadecimale, col suffisso u)", (int)(e - s), s);
  if (e - s >= VC_NAME)
    return vc_fail(line, "costante troppo lunga");
  memcpy(t->text, s, (size_t)(e - s));
  t->value = v;
  return (int)(e - s);
}

int vc_lex(const char* s, TokList* out)
{
  int line = 1;
  out->count = 0;
  for (;;)
  {
    // gli spazi e i commenti
    if (*s == '\n') { ++line; ++s; continue; }
    if (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\f' || *s == '\v') { ++s; continue; }
    if (s[0] == '/' && s[1] == '/')
    {
      while (*s && *s != '\n') ++s;
      continue;
    }
    if (s[0] == '/' && s[1] == '*')
    {
      int start = line;
      s += 2;
      while (*s && !(s[0] == '*' && s[1] == '/'))
      {
        if (*s == '\n') ++line;
        ++s;
      }
      if (!*s) return vc_fail(start, "commento senza chiusura");
      s += 2;
      continue;
    }

    if (!*s)
      return push(out, TK_EOF, line) ? 0 : -1;

    if (is_alpha(*s))
    {
      const char* b = s;
      while (is_alpha(*s) || is_digit(*s)) ++s;
      if (s - b >= VC_NAME)
        return vc_fail(line, "'%.16s...': nome troppo lungo (al massimo %d caratteri)",
                       b, VC_NAME - 1);
      Tok* t = push(out, TK_IDENT, line);
      if (!t) return -1;
      memcpy(t->text, b, (size_t)(s - b));
      continue;
    }

    if (is_digit(*s))
    {
      Tok* t = push(out, TK_NUM, line);
      if (!t) return -1;
      int n = lex_number(s, line, t);
      if (n < 0) return -1;
      s += n;
      continue;
    }

    if ((unsigned char)*s < 0x20 || (unsigned char)*s >= 0x7f)
      return vc_fail(line, "carattere 0x%02x: non e' VC", (unsigned char)*s);

    Tok* t = push(out, TK_PUNCT, line);
    if (!t) return -1;
    size_t n = 1;
    for (int i = 0; g_punct_long[i] != NULL; ++i)
    {
      size_t k = strlen(g_punct_long[i]);
      if (strncmp(s, g_punct_long[i], k) == 0) { n = k; break; }
    }
    memcpy(t->text, s, n);
    s += n;
  }
}
