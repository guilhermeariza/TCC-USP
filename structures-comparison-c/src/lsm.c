#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include "lsm.h"
#include "util.h"

#ifndef _WIN32
#include <dirent.h>
#include <time.h>
#endif

/* ================================================================== */
/* MemTable (BST simples)                                              */
/* ================================================================== */

typedef struct MemNode {
    uint64_t key;
    uint64_t value;
    int is_tombstone;
    struct MemNode *left, *right;
} MemNode;

/* Formato binario de entrada na SSTable (24 bytes, alinhado) */
typedef struct {
    uint64_t key;
    uint64_t value;
    uint32_t is_tombstone;
    uint32_t _padding;
} SSTEntry;
#define SST_ENTRY_SIZE 24

/* Indice de SSTables com min/max key para otimizar busca */
typedef struct SSTInfo {
    char path[512];
    uint64_t min_key;
    uint64_t max_key;
    int entry_count;    /* Numero de entradas na SSTable */
    struct SSTInfo *next;
} SSTInfo;

typedef struct LSMTree {
    MemNode  *memtable_root;
    size_t    size;
    size_t    threshold;
    char     *data_dir;
    pthread_rwlock_t memtable_lock;  /* Protege memtable_root e size */
    pthread_mutex_t  sst_lock;       /* Protege sst_list e sst_counter */
    SSTInfo  *sst_list;     /* Lista de SSTables (mais recente primeiro) */
    int       sst_counter;  /* Contador para nomes unicos */
} LSMTree;

static MemNode* mn_create(uint64_t k, uint64_t v, int tomb) {
    MemNode* n = (MemNode*)malloc(sizeof(MemNode));
    n->key = k; n->value = v; n->is_tombstone = tomb;
    n->left = n->right = NULL;
    return n;
}

static MemNode* mn_insert(MemNode* root, uint64_t k, uint64_t v, int tomb, size_t *size_counter) {
    if (!root) {
        (*size_counter)++;
        return mn_create(k, v, tomb);
    }
    if (k < root->key)      root->left  = mn_insert(root->left,  k, v, tomb, size_counter);
    else if (k > root->key) root->right = mn_insert(root->right, k, v, tomb, size_counter);
    else {
        root->value = v;
        root->is_tombstone = tomb;
    }
    return root;
}

static void mn_free(MemNode* root) {
    if (!root) return;
    mn_free(root->left);
    mn_free(root->right);
    free(root);
}

/* ================================================================== */
/* Flush da MemTable para SSTable                                      */
/* ================================================================== */

/* Contexto auxiliar para flush com rastreamento de min/max */
typedef struct {
    char   *buffer;
    size_t  offset;
    size_t  limit;
    int     fd;
    uint64_t min_key;
    uint64_t max_key;
    int      first;
    int      entry_count;
} FlushCtx;

static void mn_flush_rec(MemNode* node, FlushCtx *ctx) {
    if (!node) return;
    mn_flush_rec(node->left, ctx);

    /* Rastrear min/max key */
    if (ctx->first) {
        ctx->min_key = node->key;
        ctx->max_key = node->key;
        ctx->first = 0;
    } else {
        if (node->key < ctx->min_key) ctx->min_key = node->key;
        if (node->key > ctx->max_key) ctx->max_key = node->key;
    }

    /* Formato binario: SSTEntry (24 bytes) */
    SSTEntry entry = { node->key, node->value, (uint32_t)node->is_tombstone, 0 };

    if (ctx->offset + SST_ENTRY_SIZE > ctx->limit) {
        /* Flush do buffer cheio */
        write_direct(ctx->fd, ctx->buffer, ctx->limit, -1);
        atomic_fetch_add(&physical_bytes_written, ctx->limit);
        memset(ctx->buffer, 0, ctx->limit);
        ctx->offset = 0;
    }
    memcpy(ctx->buffer + ctx->offset, &entry, SST_ENTRY_SIZE);
    ctx->offset += SST_ENTRY_SIZE;
    ctx->entry_count++;

    mn_flush_rec(node->right, ctx);
}

static void lsm_flush(LSMTree* t) {
    if (!t->memtable_root) return;

    /* Gerar nome unico para SSTable (formato binario) */
    char path[512];
    snprintf(path, sizeof(path), "%s/sst_%06d.sst", t->data_dir, t->sst_counter++);

    int fd = open_direct(path);
    if (fd == -1) return;

    /* Buffer alinhado 16KB */
    size_t buf_size = 4096 * 4;
    char *buffer = (char*)alloc_aligned(buf_size, 4096);
    if (!buffer) { close_direct(fd); return; }
    memset(buffer, 0, buf_size);

    FlushCtx ctx = {
        .buffer  = buffer,
        .offset  = 0,
        .limit   = buf_size,
        .fd      = fd,
        .min_key = 0,
        .max_key = 0,
        .first   = 1,
        .entry_count = 0
    };

    mn_flush_rec(t->memtable_root, &ctx);

    /* Flush final do buffer parcial */
    if (ctx.offset > 0) {
        /* Escrever bloco completo alinhado (resto ja e zero) */
        write_direct(fd, buffer, buf_size, -1);
        atomic_fetch_add(&physical_bytes_written, buf_size);
    }

    close_direct(fd);
    free_aligned(buffer);

    /* Registrar SSTable no indice min/max */
    if (!ctx.first) {
        SSTInfo *info = (SSTInfo*)malloc(sizeof(SSTInfo));
        strncpy(info->path, path, sizeof(info->path) - 1);
        info->path[sizeof(info->path) - 1] = '\0';
        info->min_key     = ctx.min_key;
        info->max_key     = ctx.max_key;
        info->entry_count = ctx.entry_count;
        info->next        = t->sst_list;
        t->sst_list   = info;
    }

    mn_free(t->memtable_root);
    t->memtable_root = NULL;
    t->size = 0;
}

/* ================================================================== */
/* API publica                                                         */
/* ================================================================== */

LSMTree* lsm_create(size_t threshold, const char* data_dir) {
    LSMTree* t = (LSMTree*)malloc(sizeof(LSMTree));
    t->memtable_root = NULL;
    t->size          = 0;
    t->threshold     = threshold;
    t->data_dir      = strdup(data_dir);
    t->sst_list      = NULL;
    t->sst_counter   = 0;
    pthread_rwlock_init(&t->memtable_lock, NULL);
    pthread_mutex_init(&t->sst_lock, NULL);
    return t;
}

void lsm_insert(LSMTree* t, uint64_t k, uint64_t v) {
    pthread_rwlock_wrlock(&t->memtable_lock);

    atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);

    t->memtable_root = mn_insert(t->memtable_root, k, v, 0, &t->size);
    if (t->size >= t->threshold) {
        pthread_mutex_lock(&t->sst_lock);
        lsm_flush(t);
        pthread_mutex_unlock(&t->sst_lock);
    }

    pthread_rwlock_unlock(&t->memtable_lock);
}

void lsm_delete(LSMTree* t, uint64_t k) {
    pthread_rwlock_wrlock(&t->memtable_lock);

    t->memtable_root = mn_insert(t->memtable_root, k, 0, 1, &t->size);
    if (t->size >= t->threshold) {
        pthread_mutex_lock(&t->sst_lock);
        lsm_flush(t);
        pthread_mutex_unlock(&t->sst_lock);
    }

    pthread_rwlock_unlock(&t->memtable_lock);
}

uint64_t* lsm_search(LSMTree* t, uint64_t k) {
    pthread_rwlock_rdlock(&t->memtable_lock);

    /* 1. Buscar na MemTable */
    MemNode* cur = t->memtable_root;
    while (cur) {
        if (k == cur->key) {
            int tomb = cur->is_tombstone;
            pthread_rwlock_unlock(&t->memtable_lock);
            return tomb ? NULL : (uint64_t*)0x1;
        }
        else if (k < cur->key) cur = cur->left;
        else cur = cur->right;
    }
    pthread_rwlock_unlock(&t->memtable_lock);

    /* 2. Buscar nos SSTables (mais recente primeiro, com filtro min/max).
     * Copiamos o head da lista sob o sst_lock e liberamos antes de I/O.
     * lsm_flush() so faz prepend, entao nos existentes nunca sao modificados. */
    pthread_mutex_lock(&t->sst_lock);
    SSTInfo *info = t->sst_list;
    pthread_mutex_unlock(&t->sst_lock);

    while (info) {
        /* Pular SSTables que nao contem a chave */
        if (k < info->min_key || k > info->max_key) {
            info = info->next;
            continue;
        }

        int fd = open_direct(info->path);
        if (fd != -1) {
            /* Leitura binaria via O_DIRECT em paginas de 4KB */
            void *rbuf = alloc_aligned(4096, 4096);
            if (rbuf) {
                int entries_per_page = 4096 / SST_ENTRY_SIZE; /* 170 */
                int remaining = info->entry_count;
                int64_t file_offset = 0;
                int found = 0;

                while (remaining > 0 && !found) {
                    memset(rbuf, 0, 4096);
                    read_direct(fd, rbuf, 4096, file_offset);
                    int batch = (remaining < entries_per_page) ? remaining : entries_per_page;
                    SSTEntry *entries = (SSTEntry*)rbuf;

                    for (int i = 0; i < batch; i++) {
                        if (entries[i].key == k) {
                            found = 1;
                            close_direct(fd);
                            free_aligned(rbuf);
                            return entries[i].is_tombstone ? NULL : (uint64_t*)0x1;
                        }
                        if (entries[i].key > k) break; /* Entradas ordenadas */
                    }
                    file_offset += 4096;
                    remaining -= batch;
                }
                free_aligned(rbuf);
            }
            close_direct(fd);
        }
        info = info->next;
    }

    return NULL;
}

void lsm_force_flush(LSMTree* t) {
    pthread_rwlock_wrlock(&t->memtable_lock);
    if (t->memtable_root) {
        pthread_mutex_lock(&t->sst_lock);
        lsm_flush(t);
        pthread_mutex_unlock(&t->sst_lock);
    }
    pthread_rwlock_unlock(&t->memtable_lock);
}

void lsm_free(LSMTree* t) {
    if (!t) return;
    mn_free(t->memtable_root);

    /* Liberar lista de SSTables */
    SSTInfo *info = t->sst_list;
    while (info) {
        SSTInfo *next = info->next;
        free(info);
        info = next;
    }

    pthread_rwlock_destroy(&t->memtable_lock);
    pthread_mutex_destroy(&t->sst_lock);
    if (t->data_dir) free(t->data_dir);
    free(t);
}
