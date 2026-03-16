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

/* Indice de SSTables com min/max key para otimizar busca */
typedef struct SSTInfo {
    char path[512];
    uint64_t min_key;
    uint64_t max_key;
    struct SSTInfo *next;
} SSTInfo;

typedef struct LSMTree {
    MemNode  *memtable_root;
    size_t    size;
    size_t    threshold;
    char     *data_dir;
    pthread_mutex_t lock;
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

    /* Formatar linha */
    char line[128];
    int len = snprintf(line, sizeof(line), "%lu %lu %d\n",
                       (unsigned long)node->key,
                       (unsigned long)node->value,
                       node->is_tombstone);

    if (ctx->offset + (size_t)len > ctx->limit) {
        /* Flush do buffer cheio */
        write_direct(ctx->fd, ctx->buffer, ctx->limit, -1);
        atomic_fetch_add(&physical_bytes_written, ctx->limit);
        memset(ctx->buffer, 0, ctx->limit);
        ctx->offset = 0;
    }
    memcpy(ctx->buffer + ctx->offset, line, (size_t)len);
    ctx->offset += (size_t)len;

    mn_flush_rec(node->right, ctx);
}

static void lsm_flush(LSMTree* t) {
    if (!t->memtable_root) return;

    /* Gerar nome unico para SSTable */
    char path[512];
    snprintf(path, sizeof(path), "%s/sst_%06d.txt", t->data_dir, t->sst_counter++);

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
        .first   = 1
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
        info->min_key = ctx.min_key;
        info->max_key = ctx.max_key;
        info->next    = t->sst_list;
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
    pthread_mutex_init(&t->lock, NULL);
    return t;
}

void lsm_insert(LSMTree* t, uint64_t k, uint64_t v) {
    pthread_mutex_lock(&t->lock);

    atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);

    t->memtable_root = mn_insert(t->memtable_root, k, v, 0, &t->size);
    if (t->size >= t->threshold) {
        lsm_flush(t);
    }

    pthread_mutex_unlock(&t->lock);
}

void lsm_delete(LSMTree* t, uint64_t k) {
    pthread_mutex_lock(&t->lock);

    t->memtable_root = mn_insert(t->memtable_root, k, 0, 1, &t->size);
    if (t->size >= t->threshold) {
        lsm_flush(t);
    }

    pthread_mutex_unlock(&t->lock);
}

uint64_t* lsm_search(LSMTree* t, uint64_t k) {
    pthread_mutex_lock(&t->lock);

    /* 1. Buscar na MemTable */
    MemNode* cur = t->memtable_root;
    while (cur) {
        if (k == cur->key) {
            int tomb = cur->is_tombstone;
            pthread_mutex_unlock(&t->lock);
            /* Retorna sentinel (nao-NULL) indicando "encontrado".
             * O chamador (main.c) nunca dereferencia o ponteiro retornado,
             * apenas verifica NULL vs nao-NULL. */
            return tomb ? NULL : (uint64_t*)0x1;
        }
        else if (k < cur->key) cur = cur->left;
        else cur = cur->right;
    }

    /* 2. Buscar nos SSTables (mais recente primeiro, com filtro min/max).
     * Copiamos a lista de SSTables sob o lock para evitar use-after-free,
     * mas liberamos o lock antes de fazer I/O em disco (evita deadlock
     * quando ha muitos SSTables). lsm_flush() so adiciona ao inicio da
     * lista (prepend), entao nos existentes nunca sao modificados. */
    SSTInfo *info = t->sst_list;
    pthread_mutex_unlock(&t->lock);

    while (info) {
        /* Pular SSTables que nao contem a chave */
        if (k < info->min_key || k > info->max_key) {
            info = info->next;
            continue;
        }

        FILE *f = fopen(info->path, "r");
        if (f) {
            unsigned long fk, fv;
            int ftomb;
            while (fscanf(f, "%lu %lu %d", &fk, &fv, &ftomb) == 3) {
                if ((uint64_t)fk == k) {
                    fclose(f);
                    return ftomb ? NULL : (uint64_t*)0x1;
                }
            }
            fclose(f);
        }
        info = info->next;
    }

    return NULL;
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

    pthread_mutex_destroy(&t->lock);
    if (t->data_dir) free(t->data_dir);
    free(t);
}
