/* toolb dispatcher (spec/m1.md 1.2): multi-call or argv[0] name. */
#include <string.h>

#include "toolb/diag.h"
#include "toolb/registry.h"
#include "toolb/stream.h"

static const struct toolb_command *find(const char *name) {
  size_t lo = 0, hi = toolb_command_count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int c = strcmp(name, toolb_commands[mid].name);
    if (c == 0) return &toolb_commands[mid];
    if (c < 0) hi = mid;
    else lo = mid + 1;
  }
  return NULL;
}

static int usage(void) {
  tb_diag_plain("usage: toolb NAME [ARG]...");
  return 2;
}

static int not_found(const char *name) {
  tb_diag_set_command(name);
  tb_diag("command not found");
  return 127;
}

static int run(const struct toolb_command *c, int argc, char **argv) {
  tb_diag_set_command(c->name);
  int status = c->main(argc, argv);
  tb_out_flush();
  return status;
}

int main(int argc, char **argv) {
  const char *arg0 = argc > 0 ? argv[0] : "toolb";
  const char *slash = strrchr(arg0, '/');
  const char *prog = slash ? slash + 1 : arg0;
  if (strcmp(prog, "toolb") != 0) {
    const struct toolb_command *c = find(prog);
    if (!c) return not_found(prog);
    return run(c, argc, argv);
  }
  if (argc < 2) return usage();
  const char *a = argv[1];
  if (strcmp(a, "--list") == 0) {
    if (argc != 2) return usage();
    for (size_t i = 0; i < toolb_command_count; i++) {
      tb_out_str(toolb_commands[i].name);
      tb_out_byte('\n');
    }
    tb_out_flush();
    return 0;
  }
  if (strcmp(a, "--help") == 0) {
    if (argc != 3) return usage();
    const struct toolb_command *c = find(argv[2]);
    if (!c) return not_found(argv[2]);
    tb_out_str(c->help);
    tb_out_flush();
    return 0;
  }
  if (a[0] == '-') return usage();
  const struct toolb_command *c = find(a);
  if (!c) return not_found(a);
  return run(c, argc - 1, argv + 1);
}
