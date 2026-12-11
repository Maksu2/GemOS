#include "term_commands.h"

#include "term_util.h"

#include <gemos/user_api.h>

#include <stddef.h>
#include <stdint.h>

static void term_append_u32_line(term_model_t *model, const char *label,
                                 uint32_t value) {
  char number[16];
  char line[UTERM2_LINE_MAX + 1U];
  size_t label_length;
  size_t number_length;

  term_u32_to_text(value, number, sizeof(number));
  label_length = term_strlen(label);
  number_length = term_strlen(number);

  line[0] = '\0';
  term_copy(line, sizeof(line), label);
  term_copy_n(line + label_length, sizeof(line) - label_length, number,
              number_length);
  term_model_append_text(model, UTERM2_TEXT_STYLE, line);
}

static void term_net_get(term_model_t *model, const char *args) {
  char url[UTERM2_LINE_MAX + 1U];
  const char *end = args;
  while (*end && *end != ' ') ++end;
  term_copy_n(url, sizeof(url), args, (size_t)(end - args));
  while (*end == ' ') ++end;
  const char *path = *end ? end : "/Home/download.bin";
  term_model_append_text(model, UTERM2_HINT_STYLE, "HTTP download...");
  int32_t result = gemos_syscall2(SYS_net_get, (uintptr_t)url, (uintptr_t)path);
  if (result >= 0) {
    term_append_u32_line(model, "Saved bytes: ", (uint32_t)result);
    term_model_append_text(model, UTERM2_TEXT_STYLE, path);
    gemos_debug_write("[NET] download saved\n", 21);
    return;
  }
  const char *message;
  switch (result) {
  case GEMOS_ERR_NET_ADAPTER: message = "No supported network adapter"; break;
  case GEMOS_ERR_NET_DHCP: message = "No IPv4 address from DHCP"; break;
  case GEMOS_ERR_NET_TIMEOUT: message = "HTTP download timed out"; break;
  case GEMOS_ERR_EXIST: message = "Output file already exists"; break;
  case GEMOS_ERR_TOO_BIG: message = "HTTP response too large"; break;
  case GEMOS_ERR_FORMAT: message = "Unsupported or incomplete HTTP response"; break;
  case GEMOS_ERR_BUSY: message = "A download is already in progress"; break;
  case GEMOS_ERR_INVAL: message = "Use net get http://IPv4[:port]/path [output]"; break;
  default: message = "Download or write failed"; break;
  }
  term_model_append_text(model, UTERM2_ERROR_STYLE, message);
  char log[UTERM2_LINE_MAX + 2U];
  term_copy(log, sizeof(log), message);
  size_t length = term_strlen(log);
  log[length++] = '\n';
  gemos_debug_write(log, length);
}

void term_commands_execute(term_model_t *model, const char *command) {
  if (model == 0 || command == 0) {
    return;
  }

  if (command[0] == '\0') {
    return;
  }

  term_model_history_commit(model, command);

  if (term_streq(command, "help")) {
    term_model_append_text(model, UTERM2_HINT_STYLE,
                           "help  echo  clear  exit  pid  ticks  net get");
  } else if (term_streq(command, "echo")) {
    term_model_append_text(model, UTERM2_TEXT_STYLE, "");
  } else if (term_starts_with(command, "echo ")) {
    term_model_append_text(model, UTERM2_TEXT_STYLE, command + 5);
  } else if (term_streq(command, "clear")) {
    term_model_clear_transcript(model);
  } else if (term_streq(command, "exit")) {
    model->should_exit = 1;
    model->dirty = 1;
  } else if (term_streq(command, "pid")) {
    term_append_u32_line(model, "pid=", (uint32_t)gemos_getpid());
  } else if (term_streq(command, "ticks")) {
    term_append_u32_line(model, "ticks=", (uint32_t)gemos_ticks_ms());
  } else if (term_starts_with(command, "net get ")) {
    term_net_get(model, command + 8);
  } else {
    term_model_append_text(model, UTERM2_ERROR_STYLE, "unknown command");
  }
}
