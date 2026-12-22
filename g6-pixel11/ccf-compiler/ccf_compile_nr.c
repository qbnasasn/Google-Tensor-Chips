/* ccf_compile_nr: on-device AOT compile (tflite -> DGC0) with the stock vendor compiler, no root. MIT, by Thr45hx (xThr45hx).
   Build (Termux / NDK): clang -O2 -Wall -Wl,--export-dynamic -o ccf_compile_nr ccf_compile_nr.c -ldl
   ccf_compile_nr <in.tflite> <out.dgc0> [workdir]   (env CCF_LIB = compiler .so, default the /vendor copy;
   CCF_PROP_<prop_with_underscores>=v overrides a property, CCF_PROP_LOG=1 logs property reads)
   The vendor compiler writes its output into /data/vendor/edgetpu/cache (system:system 0770), which is
   the only reason the original ccf_compile needed root. The file calls below (open/fopen/stat/statfs/access/mkdir/mkstemp/opendir/unlink/rename) rewrite /data/vendor/edgetpu/
   to a private work dir (fresh per compile, so a stale cached program is never reused). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <dirent.h>
#include <ftw.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

typedef int (*fn_compile)(int in_fd, size_t in_size, const void *opts, size_t opts_size,
                          int *out_fd, size_t *out_bytes, char **out_status);
typedef void (*fn_free)(void *);

static const char kPfx[] = "/data/vendor/edgetpu/";
static char g_dir[512];

static const char *rw(const char *p, char *buf, size_t n) {
  if (g_dir[0] && p && strncmp(p, kPfx, sizeof kPfx - 1) == 0) {
    snprintf(buf, n, "%s/%s", g_dir, p + sizeof kPfx - 1);
    return buf;
  }
  return p;
}

typedef FILE *(*t_fopen)(const char *, const char *);
typedef int (*t_stat)(const char *, struct stat *);
typedef int (*t_access)(const char *, int);
typedef int (*t_mkdir)(const char *, mode_t);
typedef int (*t_unlink)(const char *);
typedef int (*t_rename)(const char *, const char *);
typedef DIR *(*t_opendir)(const char *);
typedef int (*t_mkstemp)(char *);
typedef int (*t_statfs)(const char *, struct statfs *);
#define REAL(name) static t_##name real_##name; if (!real_##name) real_##name = (t_##name)dlsym(RTLD_NEXT, #name)

__attribute__((visibility("default"))) int open(const char *p, int f, ...) {
  mode_t m = 0;
  if (f & O_CREAT) { va_list a; va_start(a, f); m = (mode_t)va_arg(a, int); va_end(a); }
  char b[1024];
  return (int)syscall(SYS_openat, AT_FDCWD, rw(p, b, sizeof b), f, m);
}
__attribute__((visibility("default"))) FILE *fopen(const char *p, const char *mode) {
  REAL(fopen); char b[1024]; return real_fopen(rw(p, b, sizeof b), mode);
}
__attribute__((visibility("default"))) int stat(const char *p, struct stat *st) {
  REAL(stat); char b[1024]; return real_stat(rw(p, b, sizeof b), st);
}
__attribute__((visibility("default"))) int access(const char *p, int m) {
  REAL(access); char b[1024]; return real_access(rw(p, b, sizeof b), m);
}
__attribute__((visibility("default"))) int mkdir(const char *p, mode_t m) {
  REAL(mkdir); char b[1024]; return real_mkdir(rw(p, b, sizeof b), m);
}
__attribute__((visibility("default"))) int unlink(const char *p) {
  REAL(unlink); char b[1024]; return real_unlink(rw(p, b, sizeof b));
}
__attribute__((visibility("default"))) int rename(const char *a, const char *z) {
  REAL(rename); char b1[1024], b2[1024];
  return real_rename(rw(a, b1, sizeof b1), rw(z, b2, sizeof b2));
}

__attribute__((visibility("default"))) DIR *opendir(const char *p) {
  REAL(opendir); char b[1024]; return real_opendir(rw(p, b, sizeof b));
}
__attribute__((visibility("default"))) int statfs(const char *p, struct statfs *st) {
  REAL(statfs); char b[1024]; return real_statfs(rw(p, b, sizeof b), st);
}

/* Properties: CCF_PROP_<name with . -> _>=value overrides (works without a property service, e.g. under qemu);
   CCF_PROP_LOG=1 prints every property the compiler reads. */
typedef int (*t_propget)(const char *, char *);
__attribute__((visibility("default"))) int __system_property_get(const char *name, char *value) {
  static t_propget real; if (!real) real = (t_propget)dlsym(RTLD_NEXT, "__system_property_get");
  char key[160] = "CCF_PROP_"; size_t k = strlen(key);
  for (const char *p = name; *p && k < sizeof key - 1; ++p) key[k++] = (*p == '.') ? '_' : *p;
  key[k] = 0;
  const char *ov = getenv(key); int n;
  if (ov) { n = (int)strlen(ov); if (n > 91) n = 91; memcpy(value, ov, (size_t)n); value[n] = 0; }
  else n = real ? real(name, value) : (value[0] = 0, 0);
  if (getenv("CCF_PROP_LOG")) fprintf(stderr, "[ccf] property %s = \"%s\"%s\n", name, value, ov ? " (override)" : "");
  return n;
}

/* mkstemp fills in the template: run it on the rewritten path, then copy the generated name back. */
__attribute__((visibility("default"))) int mkstemp(char *t) {
  REAL(mkstemp);
  char b[1024];
  const char *r = rw(t, b, sizeof b);
  if (r == t) return real_mkstemp(t);
  int fd = real_mkstemp(b);
  size_t lt = strlen(t), lb = strlen(b);
  if (fd >= 0 && lt >= 6 && lb >= 6) memcpy(t + lt - 6, b + lb - 6, 6);
  return fd;
}

/* ashmem shim: the compiler first looks for ASharedMemory_create / ashmem_create_region in the already-loaded objects
   ("Unable to find ashmem symbols from the default shared objects") and only then dlopens libandroid.so / libcutils.so.
   Exporting both here (memfd-backed) makes it work where those libraries are missing (qemu sysroot), with no offsets. */
static int shm_create(const char *name, size_t size);
__attribute__((visibility("default"))) int ASharedMemory_create(const char *name, size_t size) { return shm_create(name, size); }
__attribute__((visibility("default"))) int ashmem_create_region(const char *name, size_t size) { return shm_create(name, size); }
static int shm_create(const char *name, size_t size) {
  int fd = (int)syscall(SYS_memfd_create, name ? name : "compiled_model.dgc0", 1 | 2);
  if (fd < 0) return -1;
  if (ftruncate(fd, (off_t)size) < 0) { close(fd); return -1; }
  return fd;
}

static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *f) {
  (void)st; (void)flag; (void)f; return remove(p);
}
static void rm_tree(const char *d) {
  if (nftw(d, rm_one, 16, FTW_DEPTH | FTW_PHYS) != 0 && errno != ENOENT) fprintf(stderr, "warn: could not remove %s\n", d);
}

static void at_exit_rm(void) { if (g_dir[0]) { rm_tree(g_dir); g_dir[0] = 0; } }

/* The compiler sometimes ends the process with _exit (bad model), which skips atexit: remove work dirs
   of dead earlier runs. */
static void sweep_stale(const char *base) {
  DIR *d = opendir(base);
  if (!d) return;
  struct dirent *e;
  char p[700];
  while ((e = readdir(d))) {
    int pid;
    if (sscanf(e->d_name, "ccf.%d", &pid) == 1 && pid > 0 && kill(pid, 0) < 0 && errno == ESRCH) {
      snprintf(p, sizeof p, "%s/%s", base, e->d_name);
      rm_tree(p);
    }
  }
  closedir(d);
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s <in.tflite> <out.dgc0> [workdir]\n", argv[0]); return 2; }
  const char *base = argc > 3 ? argv[3] : (getenv("TMPDIR") ? getenv("TMPDIR") : "/data/local/tmp");
  sweep_stale(base);
  snprintf(g_dir, sizeof g_dir, "%s/ccf.%d", base, (int)getpid());
  char sub[600];
  if (mkdir(g_dir, 0700) && errno != EEXIST) { perror(g_dir); return 1; }
  atexit(at_exit_rm);
  snprintf(sub, sizeof sub, "%s/cache", g_dir);
  mkdir(sub, 0700);
  setenv("TMPDIR", g_dir, 1);
  if (getenv("CCF_NOREWRITE")) g_dir[0] = 0; /* debug: interposers pass paths through */

  const char *lp = getenv("CCF_LIB") ? getenv("CCF_LIB") : "/vendor/lib64/libedgetpu_tflite_compiler.so";
  void *lib = dlopen(lp, RTLD_NOW);
  if (!lib) { fprintf(stderr, "dlopen: %s\n", dlerror()); rm_tree(g_dir); return 1; }
  fn_compile compile = (fn_compile)dlsym(lib, "CompileTfliteFlatbuffer");
  fn_free lfree = (fn_free)dlsym(lib, "LibEdgetpuTfliteCompilerFree");
  if (!compile) { fprintf(stderr, "dlsym CompileTfliteFlatbuffer failed\n"); rm_tree(g_dir); return 1; }

  static const char opts[] = "\x18\x1a";
  int fd = open(argv[1], O_RDONLY);
  if (fd < 0) { perror(argv[1]); rm_tree(g_dir); return 1; }
  off_t sz = lseek(fd, 0, SEEK_END);
  lseek(fd, 0, SEEK_SET);

  int out_fd = -1; size_t out_bytes = 0; char *status = NULL;
  int ret = compile(fd, (size_t)sz, opts, 2, &out_fd, &out_bytes, &status);
  fprintf(stderr, "[%s] ret=%d out_bytes=%zu status=\"%s\"\n", argv[1], ret, out_bytes, status ? status : "null");

  int rc = 1;
  if (ret == 0 && out_fd >= 0 && out_bytes > 0) {
    int of = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (of < 0) perror(argv[2]);
    void *m = mmap(NULL, out_bytes, PROT_READ, MAP_SHARED, out_fd, 0);
    if (of >= 0 && m != MAP_FAILED && write(of, m, out_bytes) == (ssize_t)out_bytes) rc = 0;
    if (m != MAP_FAILED) munmap(m, out_bytes);
    if (of >= 0) close(of);
    close(out_fd);
    if (rc == 0) fprintf(stderr, "    saved %s (%zu bytes)\n", argv[2], out_bytes);
  }
  if (status && lfree) lfree(status);
  close(fd);
  rm_tree(g_dir);
  g_dir[0] = 0;
  return rc;
}
