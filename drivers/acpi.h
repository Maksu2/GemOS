#ifndef ACPI_H
#define ACPI_H

#include <stdbool.h>

/* Discover immutable firmware tables before memory allocation uses the RAM. */
void acpi_init(void);
bool acpi_enter_s5(void);

#endif
