#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bptree.h"
#include "util.h"

/* ================================================================== */
/* Funcoes internas                                                    */
/* ================================================================== */

static void free_bpnode(BPTreeNode *node);

static BPTreeNode* create_leaf(int t) {
    BPTreeNode *node = (BPTreeNode*)malloc(sizeof(BPTreeNode));
    node->t        = t;
    node->is_leaf  = true;
    node->num_keys = 0;
    node->keys     = (uint64_t*)malloc(sizeof(uint64_t) * (2 * t));     /* Folha: max 2t-1 chaves + 1 extra para split */
    node->values   = (uint64_t*)malloc(sizeof(uint64_t) * (2 * t));
    node->children = NULL;
    node->next     = NULL;
    node->prev     = NULL;
    return node;
}

static BPTreeNode* create_internal(int t) {
    BPTreeNode *node = (BPTreeNode*)malloc(sizeof(BPTreeNode));
    node->t        = t;
    node->is_leaf  = false;
    node->num_keys = 0;
    node->keys     = (uint64_t*)malloc(sizeof(uint64_t) * (2 * t));     /* Interno: max 2t-1 chaves + 1 extra */
    node->values   = NULL;
    node->children = (BPTreeNode**)malloc(sizeof(BPTreeNode*) * (2 * t + 1));
    node->next     = NULL;
    node->prev     = NULL;
    return node;
}

/* Flush de todas as paginas sujas do buffer pool */
static void bp_bufferpool_flush(BPTree *tree) {
    BPBufferPool *bp = &tree->pool;
    for (int i = 0; i < BPTREE_POOL_SIZE; i++) {
        if (bp->dirty[i]) {
            int64_t offset = (int64_t)(bp->page_ids[i]) * 4096;
            write_direct(tree->fd, tree->aligned_buf, 4096, offset);
            atomic_fetch_add(&physical_bytes_written, 4096);
            bp->dirty[i] = 0;
        }
    }
    bp->num_dirty = 0;
}

/* Marcar pagina como suja no buffer pool */
static void bp_bufferpool_mark_dirty(BPTree *tree, uint64_t page_id) {
    if (tree->fd == -1 || !tree->aligned_buf) return;
    BPBufferPool *bp = &tree->pool;

    for (int i = 0; i < BPTREE_POOL_SIZE; i++) {
        if (bp->dirty[i] && bp->page_ids[i] == page_id) {
            return;
        }
    }

    if (bp->num_dirty >= BPTREE_POOL_SIZE) {
        bp_bufferpool_flush(tree);
    }

    for (int i = 0; i < BPTREE_POOL_SIZE; i++) {
        if (!bp->dirty[i]) {
            bp->dirty[i] = 1;
            bp->page_ids[i] = page_id;
            bp->num_dirty++;
            return;
        }
    }
}

void bptree_flush_pool(BPTree *tree) {
    pthread_rwlock_wrlock(&tree->rwlock);
    bp_bufferpool_flush(tree);
    pthread_rwlock_unlock(&tree->rwlock);
}

/* Simulacao de leitura de pagina 4KB do disco (O_DIRECT).
 * Usa buffer local para permitir leituras concorrentes sob rdlock. */
static void simulate_disk_read(BPTree *tree, unsigned int *seed) {
    if (tree->fd == -1) return;
    void *rbuf = alloc_aligned(4096, 4096);
    if (!rbuf) return;
    int64_t offset = ((int64_t)(rand_r(seed) % 25600)) * 4096;
    read_direct(tree->fd, rbuf, 4096, offset);
    free_aligned(rbuf);
}

/* ================================================================== */
/* Busca: desce ate a folha e procura a chave                          */
/* ================================================================== */

/* Encontrar a folha que deveria conter a chave */
static BPTreeNode* find_leaf(BPTreeNode *node, uint64_t key) {
    if (!node) return NULL;
    while (!node->is_leaf) {
        int i = 0;
        while (i < node->num_keys && key >= node->keys[i]) i++;
        node = node->children[i];
    }
    return node;
}

uint64_t* bptree_search(BPTree *tree, uint64_t key, unsigned int *seed) {
    pthread_rwlock_rdlock(&tree->rwlock);
    simulate_disk_read(tree, seed);  /* Simular leitura de pagina do disco */
    BPTreeNode *leaf = find_leaf(tree->root, key);
    if (!leaf) {
        pthread_rwlock_unlock(&tree->rwlock);
        return NULL;
    }
    for (int i = 0; i < leaf->num_keys; i++) {
        if (leaf->keys[i] == key) {
            uint64_t *res = &leaf->values[i];
            pthread_rwlock_unlock(&tree->rwlock);
            return res;
        }
    }
    pthread_rwlock_unlock(&tree->rwlock);
    return NULL;
}

/* ================================================================== */
/* Split de folha: mediana COPIADA para o pai                          */
/* ================================================================== */

/* Inserir chave em no interno (nao-cheio) na posicao correta */
static void insert_into_internal(BPTreeNode *node, int idx, uint64_t key, BPTreeNode *right_child) {
    for (int i = node->num_keys; i > idx; i--) {
        node->keys[i] = node->keys[i - 1];
        node->children[i + 1] = node->children[i];
    }
    node->keys[idx] = key;
    node->children[idx + 1] = right_child;
    node->num_keys++;
}

/* Resultado de split: chave promovida + novo no */
typedef struct {
    uint64_t promoted_key;
    BPTreeNode *new_node;
    int did_split;
} SplitResult;

static SplitResult split_leaf(BPTreeNode *leaf, int t) {
    SplitResult res = {0, NULL, 1};
    int mid = leaf->num_keys / 2;

    BPTreeNode *new_leaf = create_leaf(t);

    /* Copiar metade superior para nova folha */
    int new_count = leaf->num_keys - mid;
    for (int i = 0; i < new_count; i++) {
        new_leaf->keys[i]   = leaf->keys[mid + i];
        new_leaf->values[i] = leaf->values[mid + i];
    }
    new_leaf->num_keys = new_count;
    leaf->num_keys     = mid;

    /* Manter lista encadeada de folhas */
    new_leaf->next = leaf->next;
    new_leaf->prev = leaf;
    if (leaf->next) leaf->next->prev = new_leaf;
    leaf->next = new_leaf;

    /* B+Tree: mediana e COPIADA para o pai (folha mantem a chave) */
    res.promoted_key = new_leaf->keys[0];
    res.new_node     = new_leaf;
    return res;
}

static SplitResult split_internal(BPTreeNode *node, int t) {
    SplitResult res = {0, NULL, 1};
    int mid = node->num_keys / 2;

    BPTreeNode *new_int = create_internal(t);

    /* B+Tree: mediana e MOVIDA para o pai (removida do no) */
    res.promoted_key = node->keys[mid];

    /* Copiar chaves apos a mediana */
    int new_count = node->num_keys - mid - 1;
    for (int i = 0; i < new_count; i++) {
        new_int->keys[i] = node->keys[mid + 1 + i];
    }
    /* Copiar filhos apos a mediana */
    for (int i = 0; i <= new_count; i++) {
        new_int->children[i] = node->children[mid + 1 + i];
    }
    new_int->num_keys = new_count;
    node->num_keys    = mid;

    res.new_node = new_int;
    return res;
}

/* ================================================================== */
/* Insercao recursiva com propagacao de split                          */
/* ================================================================== */

static SplitResult bptree_insert_rec(BPTree *tree, BPTreeNode *node, uint64_t key, uint64_t value) {
    SplitResult no_split = {0, NULL, 0};
    int t = tree->t;

    if (node->is_leaf) {
        /* Verificar se a chave ja existe (update) */
        for (int i = 0; i < node->num_keys; i++) {
            if (node->keys[i] == key) {
                node->values[i] = value;
                return no_split;
            }
        }

        /* Inserir na posicao correta */
        int i = node->num_keys - 1;
        while (i >= 0 && key < node->keys[i]) {
            node->keys[i + 1]   = node->keys[i];
            node->values[i + 1] = node->values[i];
            i--;
        }
        node->keys[i + 1]   = key;
        node->values[i + 1] = value;
        node->num_keys++;

        /* Verificar se precisa split */
        if (node->num_keys >= 2 * t) {
            return split_leaf(node, t);
        }
        return no_split;
    }

    /* No interno: encontrar filho correto */
    int i = 0;
    while (i < node->num_keys && key >= node->keys[i]) i++;

    SplitResult child_result = bptree_insert_rec(tree, node->children[i], key, value);

    if (!child_result.did_split) return no_split;

    /* Filho fez split: inserir chave promovida neste no */
    insert_into_internal(node, i, child_result.promoted_key, child_result.new_node);

    /* Verificar se este no tambem precisa split */
    if (node->num_keys >= 2 * t) {
        return split_internal(node, t);
    }
    return no_split;
}

void bptree_insert(BPTree *tree, uint64_t key, uint64_t value) {
    atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);
    uint64_t page_id = key / (uint64_t)(2 * tree->t - 1);
    bp_bufferpool_mark_dirty(tree, page_id);

    SplitResult result = bptree_insert_rec(tree, tree->root, key, value);

    if (result.did_split) {
        /* Raiz fez split: criar nova raiz */
        BPTreeNode *new_root = create_internal(tree->t);
        new_root->keys[0]     = result.promoted_key;
        new_root->children[0] = tree->root;
        new_root->children[1] = result.new_node;
        new_root->num_keys    = 1;
        tree->root = new_root;
    }
}

void bptree_insert_mt(BPTree *tree, uint64_t key, uint64_t value) {
    pthread_rwlock_wrlock(&tree->rwlock);
    bptree_insert(tree, key, value);
    pthread_rwlock_unlock(&tree->rwlock);
}

/* ================================================================== */
/* Delete simplificado: remover da folha sem rebalanceamento           */
/* Mesma abordagem do B-Tree — foco no benchmark de I/O               */
/* ================================================================== */

void bptree_delete(BPTree *tree, uint64_t key) {
    pthread_rwlock_wrlock(&tree->rwlock);

    BPTreeNode *leaf = find_leaf(tree->root, key);
    if (!leaf) {
        pthread_rwlock_unlock(&tree->rwlock);
        return;
    }

    for (int i = 0; i < leaf->num_keys; i++) {
        if (leaf->keys[i] == key) {
            /* Shift para remover */
            for (int j = i; j < leaf->num_keys - 1; j++) {
                leaf->keys[j]   = leaf->keys[j + 1];
                leaf->values[j] = leaf->values[j + 1];
            }
            leaf->num_keys--;
            uint64_t page_id = key / (uint64_t)(2 * tree->t - 1);
            bp_bufferpool_mark_dirty(tree, page_id);
            atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);
            break;
        }
    }

    pthread_rwlock_unlock(&tree->rwlock);
}

/* ================================================================== */
/* Range scan: percorrer lista encadeada de folhas                     */
/* A grande vantagem da B+Tree sobre B-Tree para Workload E (scans)    */
/* ================================================================== */

BPRangeResult bptree_range_scan(BPTree *tree, uint64_t start, uint64_t end, unsigned int *seed) {
    BPRangeResult result = {NULL, NULL, 0, 0};
    int initial_cap = 256;
    result.keys     = (uint64_t*)malloc(sizeof(uint64_t) * initial_cap);
    result.values   = (uint64_t*)malloc(sizeof(uint64_t) * initial_cap);
    result.capacity = initial_cap;

    pthread_rwlock_rdlock(&tree->rwlock);

    BPTreeNode *leaf = find_leaf(tree->root, start);
    if (!leaf) {
        pthread_rwlock_unlock(&tree->rwlock);
        return result;
    }

    /* Percorrer folhas via lista encadeada */
    while (leaf) {
        simulate_disk_read(tree, seed);  /* Simular leitura de cada pagina-folha */
        for (int i = 0; i < leaf->num_keys; i++) {
            if (leaf->keys[i] > end) {
                pthread_rwlock_unlock(&tree->rwlock);
                return result;
            }
            if (leaf->keys[i] >= start) {
                /* Expandir arrays se necessario */
                if (result.count >= result.capacity) {
                    result.capacity *= 2;
                    result.keys   = (uint64_t*)realloc(result.keys,   sizeof(uint64_t) * result.capacity);
                    result.values = (uint64_t*)realloc(result.values, sizeof(uint64_t) * result.capacity);
                }
                result.keys[result.count]   = leaf->keys[i];
                result.values[result.count] = leaf->values[i];
                result.count++;
            }
        }
        leaf = leaf->next;
    }

    pthread_rwlock_unlock(&tree->rwlock);
    return result;
}

void bptree_range_free(BPRangeResult *result) {
    if (result->keys)   { free(result->keys);   result->keys = NULL; }
    if (result->values) { free(result->values); result->values = NULL; }
    result->count = result->capacity = 0;
}

/* ================================================================== */
/* Criar / liberar                                                     */
/* ================================================================== */

BPTree* bptree_create(int t, const char *data_dir) {
    BPTree *tree = (BPTree*)malloc(sizeof(BPTree));
    tree->t    = t;
    tree->root = create_leaf(t);
    pthread_rwlock_init(&tree->rwlock, NULL);

    /* Buffer alinhado para O_DIRECT */
    tree->aligned_buf = alloc_aligned(4096, 4096);
    if (tree->aligned_buf) {
        memset(tree->aligned_buf, 0, 4096);
        ((char*)tree->aligned_buf)[0] = 1;
    }

    /* Arquivo de simulacao de disco */
    char path[512];
    snprintf(path, sizeof(path), "%s/bptree_disk_sim.dat", data_dir);
    tree->data_path = strdup(path);
    tree->fd = open_direct(path);

    /* Inicializar buffer pool */
    memset(&tree->pool, 0, sizeof(BPBufferPool));

    return tree;
}

static void free_bpnode(BPTreeNode *node) {
    if (!node) return;
    if (!node->is_leaf && node->children) {
        for (int i = 0; i <= node->num_keys; i++) {
            free_bpnode(node->children[i]);
        }
    }
    free(node->keys);
    if (node->values)   free(node->values);
    if (node->children) free(node->children);
    free(node);
}

void bptree_free(BPTree *tree) {
    if (!tree) return;
    free_bpnode(tree->root);
    pthread_rwlock_destroy(&tree->rwlock);
    if (tree->fd != -1) close_direct(tree->fd);
    if (tree->aligned_buf) free_aligned(tree->aligned_buf);
    if (tree->data_path) free(tree->data_path);
    free(tree);
}
