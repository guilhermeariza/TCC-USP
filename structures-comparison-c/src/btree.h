#ifndef BTREE_H
#define BTREE_H

#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>

extern _Atomic uint64_t physical_bytes_written;
extern _Atomic uint64_t logical_bytes_written;

typedef struct BTreeNode BTreeNode;

struct BTreeNode {
    uint64_t *keys;
    uint64_t *values;
    struct BTreeNode **children;
    int num_keys;
    int t;
    bool is_leaf;
};

/* Buffer pool de paginas sujas (simula cache de paginas de um SGBD) */
#define BTREE_POOL_SIZE 64  /* 64 paginas = 256KB */

typedef struct {
    uint64_t page_ids[BTREE_POOL_SIZE];
    int      dirty[BTREE_POOL_SIZE];
    int      num_dirty;
} BufferPool;

typedef struct {
    BTreeNode *root;
    int t;
    pthread_rwlock_t rwlock;
    int fd;              /* File descriptor para simulacao O_DIRECT */
    void *aligned_buf;   /* Buffer alinhado 4KB para escrita */
    char *data_path;     /* Caminho completo do arquivo de disco */
    BufferPool pool;     /* Buffer pool de paginas sujas */
} BTree;

BTree*    btree_create(int t, const char *data_dir);
void      btree_insert(BTree *tree, uint64_t key, uint64_t value);
void      btree_insert_mt(BTree *tree, uint64_t key, uint64_t value);
uint64_t* btree_search(BTree *tree, uint64_t key, unsigned int *seed);
void      btree_delete(BTree *tree, uint64_t key);
void      btree_free(BTree *tree);
void      btree_flush_pool(BTree *tree);

#endif
