#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>

/* rand_r portavel (POSIX, nao existe no Windows) */
#ifdef _WIN32
#ifndef rand_r
static int util_rand_r(unsigned int *seed) {
    *seed = *seed * 1103515245 + 12345;
    return (int)((*seed / 65536) % 32768);
}
#define rand_r util_rand_r
#endif
#endif

/* strdup portavel (pode nao estar declarada em C99 estrito) */
#ifdef _WIN32
#include <string.h>
#include <stdlib.h>
#ifndef strdup
static char* util_strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *d = (char*)malloc(len);
    if (d) memcpy(d, s, len);
    return d;
}
#define strdup util_strdup
#endif
#endif

/* Contadores globais para WAF */
extern _Atomic uint64_t physical_bytes_written;
extern _Atomic uint64_t logical_bytes_written;

/* Alocacao alinhada portavel (4KB para O_DIRECT) */
void* alloc_aligned(size_t size, size_t alignment);
void  free_aligned(void *ptr);

/* Temporizador de alta resolucao */
double get_time_sec(void);

/* Abertura de arquivo com bypass de cache (O_DIRECT / FILE_FLAG_NO_BUFFERING) */
int open_direct(const char *path);

/* Escrita direta alinhada — pwrite portavel */
int write_direct(int fd, const void *buf, size_t size, int64_t offset);

/* Leitura direta alinhada — pread portavel */
int read_direct(int fd, void *buf, size_t size, int64_t offset);

/* Fechar file descriptor portavel */
void close_direct(int fd);

/* Criar diretorio portavel */
void ensure_dir(const char *path);

/* Remover diretorio e conteudo portavel */
void remove_dir(const char *path);

/* ------------------------------------------------------------------ */
/* Histograma de latencia (por-thread, sem lock)                       */
/* ------------------------------------------------------------------ */
typedef struct {
    double *samples;
    size_t  count;
    size_t  capacity;
    int     sorted; /* flag: 1 se ja ordenado */
} LatencyHist;

void   lat_init(LatencyHist *h, size_t capacity);
void   lat_record(LatencyHist *h, double sample_sec);
void   lat_sort(LatencyHist *h);
double lat_percentile(LatencyHist *h, double p); /* p = 0.50, 0.95, 0.99 */
double lat_avg(LatencyHist *h);
void   lat_merge(LatencyHist *dst, const LatencyHist *src);
void   lat_free(LatencyHist *h);

/* ------------------------------------------------------------------ */
/* Gerador Zipfian simplificado (theta = 0.99, padrao YCSB)           */
/* ------------------------------------------------------------------ */
typedef struct {
    uint64_t     n;
    double       theta;
    double       zeta_n;
    double       eta;
    double       alpha;
    unsigned int seed;
} ZipfianGen;

void     zipf_init(ZipfianGen *g, uint64_t n, double theta, unsigned int seed);
uint64_t zipf_next(ZipfianGen *g);

#endif
