#include "words.h"
#include "words_table.h" /* made from assets/words.tsv by tools/mkwords */
#include <string.h>

static bool polish = true;

void ui_words_set(bool value) { polish = value; }
bool ui_words_polish(void) { return polish; }

static const char *translated(const char *text) {
  unsigned low = 0, high = sizeof(words_table) / sizeof(words_table[0]);
  while (polish && low < high) {
    unsigned middle = (low + high) / 2;
    int order = strcmp(words_table[middle][0], text);
    if (!order) return words_table[middle][1];
    if (order < 0) low = middle + 1;
    else high = middle;
  }
  return text;
}

const char *ui_words(const char *text) {
  static char kept[4][192];
  static unsigned turn;
  if (!text || *text != '\1') return text;
  const char *name = strchr(++text, '\2');
  if (!name) return translated(text);
  char key[96];
  size_t n = (size_t)(name++ - text);
  if (n >= sizeof(key)) return text;
  memcpy(key, text, n);
  key[n] = '\0';
  char *out = kept[turn++ & 3U];
  size_t at = 0;
  for (const char *c = translated(key); *c && at < sizeof(kept[0]) - 1U; ++c) {
    if (*c != '%') { out[at++] = *c; continue; }
    const char *other = strchr(name, '\2'); /* more than one name */
    if (*name == '\1' && !other) { /* the name is a word of the interface */
      for (const char *w = translated(name + 1); *w && at < sizeof(kept[0]) - 1U;) out[at++] = *w++;
      name += strlen(name);
      continue;
    }
    while (*name && name != other && at < sizeof(kept[0]) - 1U) out[at++] = *name++;
    if (other) name = other + 1;
  }
  out[at] = '\0';
  return out;
}
