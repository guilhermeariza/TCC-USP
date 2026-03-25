#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "util.h"

#ifdef _WIN32
#include <windows.h>
#include <malloc.h>  /* _aligned_malloc, _aligned_free */
#include <io.h>
#include <direct.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#endif

/* ================================================================== */
/* Alocacao alinhada                                                   */
/* ================================================================== */

void* alloc_aligned(size_t size, size_t alignment) {
#ifdef _WIN32
    /* Alocacao manual alinhada para compatibilidade com MinGW antigo */
    void *raw = malloc(size + alignment + sizeof(void*));
    if (!raw) return NULL;
    void *aligned = (void*)(((size_t)raw + alignment + sizeof(void*)) & ~(alignment - 1));
    ((void**)aligned)[-1] = raw; /* Guardar ponteiro original antes do bloco alinhado */
    return aligned;
#else
    void *ptr = NULL;
    if (posix_memalign(&ptr, alignment, size) != 0) return NULL;
    return ptr;
#endif
}

void free_aligned(void *ptr) {
#ifdef _WIN32
    if (ptr) free(((void**)ptr)[-1]); /* Recuperar ponteiro original */
#else
    free(ptr);
#endif
}

/* ================================================================== */
/* Temporizador de alta resolucao                                      */
/* ================================================================== */

double get_time_sec(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int freq_init = 0;
    LARGE_INTEGER counter;
    if (!freq_init) { QueryPerformanceFrequency(&freq); freq_init = 1; }
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

/* ================================================================== */
/* I/O direto (bypass de cache do SO)                                  */
/* ================================================================== */

int open_direct(const char *path) {
#ifdef _WIN32
    /* FILE_FLAG_NO_BUFFERING exige escrita alinhada a setor (tipicamente 512 ou 4096) */
    HANDLE h = CreateFileA(path,
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL,
                           OPEN_ALWAYS,
                           FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH,
                           NULL);
    if (h == INVALID_HANDLE_VALUE) {
        /* Fallback sem bypass de cache */
        h = CreateFileA(path,
                        GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL,
                        OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
        if (h == INVALID_HANDLE_VALUE) return -1;
    }
    return _open_osfhandle((intptr_t)h, 0);
#else
    int fd = open(path, O_RDWR | O_CREAT | O_DIRECT, 0666);
    if (fd == -1) {
        /* Fallback sem O_DIRECT (filesystem pode nao suportar) */
        fd = open(path, O_RDWR | O_CREAT, 0666);
    }
    return fd;
#endif
}

int write_direct(int fd, const void *buf, size_t size, int64_t offset) {
#ifdef _WIN32
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    DWORD written = 0;
    if (offset < 0) {
        /* Escrita sequencial (append) */
        if (!WriteFile(h, buf, (DWORD)size, &written, NULL)) return -1;
    } else {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.Offset = (DWORD)((uint64_t)offset & 0xFFFFFFFFULL);
        ov.OffsetHigh = (DWORD)(((uint64_t)offset >> 32) & 0xFFFFFFFFULL);
        if (!WriteFile(h, buf, (DWORD)size, &written, &ov)) return -1;
    }
    return (int)written;
#else
    if (offset < 0) {
        /* Escrita sequencial (append) */
        return (int)write(fd, buf, size);
    }
    return (int)pwrite(fd, buf, size, (off_t)offset);
#endif
}

int read_direct(int fd, void *buf, size_t size, int64_t offset) {
#ifdef _WIN32
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    DWORD nread = 0;
    if (offset < 0) {
        /* Leitura sequencial */
        if (!ReadFile(h, buf, (DWORD)size, &nread, NULL)) return -1;
    } else {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.Offset     = (DWORD)((uint64_t)offset & 0xFFFFFFFFULL);
        ov.OffsetHigh = (DWORD)(((uint64_t)offset >> 32) & 0xFFFFFFFFULL);
        if (!ReadFile(h, buf, (DWORD)size, &nread, &ov)) return -1;
    }
    return (int)nread;
#else
    if (offset < 0) {
        return (int)read(fd, buf, size);
    }
    return (int)pread(fd, buf, size, (off_t)offset);
#endif
}

void close_direct(int fd) {
#ifdef _WIN32
    /* _open_osfhandle: _close fecha o handle subjacente */
    _close(fd);
#else
    close(fd);
#endif
}

/* ================================================================== */
/* Diretorio portavel                                                  */
/* ================================================================== */

void ensure_dir(const char *path) {
#ifdef _WIN32
    _mkdir(path);
#else
    mkdir(path, 0755);
#endif
}

void remove_dir(const char *path) {
#ifdef _WIN32
    /* Remover conteudo via cmd */
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rmdir /S /Q \"%s\" 2>NUL", path);
    system(cmd);
#else
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", path);
    system(cmd);
#endif
}

/* ================================================================== */
/* Histograma de latencia                                              */
/* ================================================================== */

void lat_init(LatencyHist *h, size_t capacity) {
    h->samples  = (double*)malloc(sizeof(double) * capacity);
    h->count    = 0;
    h->capacity = capacity;
    h->sorted   = 0;
}

void lat_record(LatencyHist *h, double sample_sec) {
    if (h->count < h->capacity) {
        h->samples[h->count++] = sample_sec;
        h->sorted = 0;
    }
}

static int cmp_double(const void *a, const void *b) {
    double da = *(const double*)a;
    double db = *(const double*)b;
    if (da < db) return -1;
    if (da > db) return  1;
    return 0;
}

void lat_sort(LatencyHist *h) {
    if (!h->sorted && h->count > 0) {
        qsort(h->samples, h->count, sizeof(double), cmp_double);
        h->sorted = 1;
    }
}

double lat_percentile(LatencyHist *h, double p) {
    if (h->count == 0) return 0.0;
    lat_sort(h);
    size_t idx = (size_t)(p * (double)(h->count - 1));
    if (idx >= h->count) idx = h->count - 1;
    return h->samples[idx];
}

double lat_avg(LatencyHist *h) {
    if (h->count == 0) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < h->count; i++) sum += h->samples[i];
    return sum / (double)h->count;
}

void lat_merge(LatencyHist *dst, const LatencyHist *src) {
    for (size_t i = 0; i < src->count; i++) {
        lat_record(dst, src->samples[i]);
    }
}

void lat_free(LatencyHist *h) {
    if (h->samples) { free(h->samples); h->samples = NULL; }
    h->count = h->capacity = 0;
}

/* ================================================================== */
/* Gerador Zipfian (metodo de rejeicao, theta=0.99 padrao YCSB)       */
/* ================================================================== */

static double zeta(uint64_t n, double theta) {
    double sum = 0.0;
    for (uint64_t i = 1; i <= n; i++) {
        sum += 1.0 / pow((double)i, theta);
    }
    return sum;
}

void zipf_init(ZipfianGen *g, uint64_t n, double theta, unsigned int seed) {
    g->n      = n;
    g->theta  = theta;
    g->seed   = seed;
    g->zeta_n = zeta(n, theta);
    double zeta2 = zeta(2, theta);
    g->alpha  = 1.0 / (1.0 - theta);
    g->eta    = (1.0 - pow(2.0 / (double)n, 1.0 - theta)) / (1.0 - zeta2 / g->zeta_n);
}

uint64_t zipf_next(ZipfianGen *g) {
    double u = (double)rand_r(&g->seed) / (double)RAND_MAX;
    double uz = u * g->zeta_n;

    if (uz < 1.0) return 0;
    if (uz < 1.0 + pow(0.5, g->theta)) return 1;

    uint64_t val = (uint64_t)((double)g->n * pow(g->eta * u - g->eta + 1.0, g->alpha));
    if (val >= g->n) val = g->n - 1;
    return val;
}
