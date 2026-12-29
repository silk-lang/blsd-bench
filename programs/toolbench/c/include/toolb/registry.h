#ifndef TOOLB_REGISTRY_H
#define TOOLB_REGISTRY_H
#include <stddef.h>

/* One enabled command. The table itself is generated from
 * spec/commands.json (runner/gen.py), sorted by name. */
typedef int (*toolb_main_fn)(int argc, char **argv);

struct toolb_command {
  const char *name;
  const char *help;
  toolb_main_fn main;
};

extern const struct toolb_command toolb_commands[];
extern const size_t toolb_command_count;

#endif
