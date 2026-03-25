#ifndef BPTREE_H
#define BPTREE_H

#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>

extern _Atomic uint64_t physical_bytes_written;
extern _Atomic uint64_t logical_bytes_written;

typedef struct BPTreeNode BPTreeNode;

struct BPTreeNode {
    uint64_t *keys;
    int num_keys;
    int t;
    bool is_leaf;
    /* Nos internos: ponteiros para filhos */
    BPTreeNode **children;
    /* Nos folha: valores e lista encadeada */
    uint64_t *values;        /* NULL para nos internos */
    BPTreeNode *next;        /* Proxima folha */
    BPTreeNode *prev;        /* Folha anterior */
};

/* Buffer pool de paginas sujas */
#define BPTREE_POOL_SIZE 64

typedef struct {
    uint64_t page_ids[BPTREE_POOL_SIZE];
    int      dirty[BPTREE_POOL_SIZE];
    int      num_dirty;
} BPBufferPool;

typedef struct {
    BPTreeNode *root;
    int t;                   /* Grau minimo (64 para comparacao justa) */
    pthread_rwlock_t rwlock;
    int fd;                  /* File descriptor para O_DIRECT */
    void *aligned_buf;       /* Buffer alinhado 4KB */
    char *data_path;
    BPBufferPool pool;       /* Buffer pool de paginas sujas */
} BPTree;

/* Resultado de range scan */
typedef struct {
    uint64_t *keys;
    uint64_t *values;
    int count;
    int capacity;
} BPRangeResult;

BPTree*       bptree_create(int t, const char *data_dir);
void          bptree_insert(BPTree *tree, uint64_t key, uint64_t value);
void          bptree_insert_mt(BPTree *tree, uint64_t key, uint64_t value);
uint64_t*     bptree_search(BPTree *tree, uint64_t key, unsigned int *seed);
void          bptree_delete(BPTree *tree, uint64_t key);
BPRangeResult bptree_range_scan(BPTree *tree, uint64_t start, uint64_t end, unsigned int *seed);
void          bptree_range_free(BPRangeResult *result);
void          bptree_free(BPTree *tree);
void          bptree_flush_pool(BPTree *tree);

#endif
