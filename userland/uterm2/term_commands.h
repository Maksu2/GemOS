#ifndef UTERM2_TERM_COMMANDS_H
#define UTERM2_TERM_COMMANDS_H

#include "term_model.h"

/* A text of the interface, in the chosen language */
void term_commands_say(term_model_t *model, uint32_t style, const char *text);
void term_commands_execute(term_model_t *model, const char *command);

#endif /* UTERM2_TERM_COMMANDS_H */
