// A small parent keeps Python's RSS out of child high-water marks.
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static long long ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC_RAW, &t);
  return t.tv_sec * 1000000000LL + t.tv_nsec;
}
int main(int argc, char **argv) {
  struct rusage r;
  int status;
  long long t = ns();
  pid_t p = fork();
  if (!p) {
    if (getenv("COUNT_LIB"))
      setenv("LD_PRELOAD", getenv("COUNT_LIB"), 1);
    execvp(argv[1], argv + 1);
    _exit(127);
  }
  if (p < 0 || wait4(p, &status, 0, &r) != p)
    return 125;
  t = ns() - t;
  FILE *f = fopen(getenv("METER_FILE"), "w");
  fprintf(f, "%lld %ld %ld %ld\n", t, r.ru_maxrss,
          r.ru_utime.tv_sec * 1000000 + r.ru_utime.tv_usec,
          r.ru_stime.tv_sec * 1000000 + r.ru_stime.tv_usec);
  fclose(f);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
