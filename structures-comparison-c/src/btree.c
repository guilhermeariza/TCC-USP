#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "btree.h"
#include "util.h"

/* ================================================================== */
/* Funcoes internas                                                    */
/* ================================================================== */

static void free_node(BTreeNode *node);

static BTreeNode* create_node(int t, bool is_leaf) {
    BTreeNode *node = (BTreeNode*)malloc(sizeof(BTreeNode));
    node->t = t;
    node->keys     = (uint64_t*)malloc(sizeof(uint64_t) * (2 * t - 1));
    node->values   = (uint64_t*)malloc(sizeof(uint64_t) * (2 * t - 1));
    node->children = (BTreeNode**)malloc(sizeof(BTreeNode*) * (2 * t));
    node->num_keys = 0;
    node->is_leaf  = is_leaf;
    return node;
}

/* Flush de todas as paginas sujas do buffer pool */
static void bufferpool_flush(BTree *tree) {
    BufferPool *bp = &tree->pool;
    for (int i = 0; i < BTREE_POOL_SIZE; i++) {
        if (bp->dirty[i]) {
            int64_t offset = (int64_t)(bp->page_ids[i]) * 4096;
            write_direct(tree->fd, tree->aligned_buf, 4096, offset);
            atomic_fetch_add(&physical_bytes_written, 4096);
            bp->dirty[i] = 0;
        }
    }
    bp->num_dirty = 0;
}

/* Marcar pagina como suja no buffer pool; faz flush se pool cheio */
static void bufferpool_mark_dirty(BTree *tree, uint64_t page_id) {
    if (tree->fd == -1 || !tree->aligned_buf) return;
    BufferPool *bp = &tree->pool;

    /* Verificar se pagina ja esta suja */
    for (int i = 0; i < BTREE_POOL_SIZE; i++) {
        if (bp->dirty[i] && bp->page_ids[i] == page_id) {
            return; /* Ja suja, sem novo I/O */
        }
    }

    /* Se pool cheio, flush todas as paginas sujas */
    if (bp->num_dirty >= BTREE_POOL_SIZE) {
        bufferpool_flush(tree);
    }

    /* Encontrar slot livre e marcar como sujo */
    for (int i = 0; i < BTREE_POOL_SIZE; i++) {
        if (!bp->dirty[i]) {
            bp->dirty[i] = 1;
            bp->page_ids[i] = page_id;
            bp->num_dirty++;
            return;
        }
    }
}

/* API publica: flush pool antes de calcular WAF */
void btree_flush_pool(BTree *tree) {
    pthread_rwlock_wrlock(&tree->rwlock);
    bufferpool_flush(tree);
    pthread_rwlock_unlock(&tree->rwlock);
}

/* Simulacao de leitura de pagina 4KB do disco (O_DIRECT).
 * Usa buffer local para permitir leituras concorrentes sob rdlock. */
static void simulate_disk_read(BTree *tree, unsigned int *seed) {
    if (tree->fd == -1) return;
    void *rbuf = alloc_aligned(4096, 4096);
    if (!rbuf) return;
    int64_t offset = ((int64_t)(rand_r(seed) % 25600)) * 4096;
    read_direct(tree->fd, rbuf, 4096, offset);
    free_aligned(rbuf);
}

/* ================================================================== */
/* Busca                                                               */
/* ================================================================== */

static uint64_t* btree_search_node(BTreeNode *node, uint64_t key) {
    int i = 0;
    while (i < node->num_keys && key > node->keys[i]) i++;
    if (i < node->num_keys && key == node->keys[i]) return &node->values[i];
    if (node->is_leaf) return NULL;
    return btree_search_node(node->children[i], key);
}

uint64_t* btree_search(BTree *tree, uint64_t key, unsigned int *seed) {
    pthread_rwlock_rdlock(&tree->rwlock);
    simulate_disk_read(tree, seed);  /* Simular leitura de pagina do disco */
    uint64_t* res = (tree->root) ? btree_search_node(tree->root, key) : NULL;
    pthread_rwlock_unlock(&tree->rwlock);
    return res;
}

/* ================================================================== */
/* Split e insercao                                                    */
/* ================================================================== */

static void btree_split_child(BTree *tree, BTreeNode *x, int i) {
    int t = tree->t;
    BTreeNode *y = x->children[i];
    BTreeNode *z = create_node(t, y->is_leaf);
    z->num_keys = t - 1;

    for (int j = 0; j < t - 1; j++) {
        z->keys[j]   = y->keys[j + t];
        z->values[j] = y->values[j + t];
    }
    if (!y->is_leaf) {
        for (int j = 0; j < t; j++) z->children[j] = y->children[j + t];
    }
    y->num_keys = t - 1;

    for (int j = x->num_keys; j >= i + 1; j--) x->children[j + 1] = x->children[j];
    x->children[i + 1] = z;

    for (int j = x->num_keys - 1; j >= i; j--) {
        x->keys[j + 1]   = x->keys[j];
        x->values[j + 1] = x->values[j];
    }
    x->keys[i]   = y->keys[t - 1];
    x->values[i] = y->values[t - 1];
    x->num_keys++;
}

static void btree_insert_non_full(BTree *tree, BTreeNode *x, uint64_t key, uint64_t value) {
    int i = x->num_keys - 1;
    if (x->is_leaf) {
        /* Verificar se a chave ja existe (update) */
        for (int j = 0; j < x->num_keys; j++) {
            if (x->keys[j] == key) {
                x->values[j] = value;
                return;
            }
        }
        while (i >= 0 && key < x->keys[i]) {
            x->keys[i + 1]   = x->keys[i];
            x->values[i + 1] = x->values[i];
            i--;
        }
        x->keys[i + 1]   = key;
        x->values[i + 1] = value;
        x->num_keys++;
    } else {
        while (i >= 0 && key < x->keys[i]) i--;
        i++;
        if (x->children[i]->num_keys == 2 * tree->t - 1) {
            btree_split_child(tree, x, i);
            if (key > x->keys[i]) i++;
        }
        btree_insert_non_full(tree, x->children[i], key, value);
    }
}

void btree_insert(BTree *tree, uint64_t key, uint64_t value) {
    atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);
    /* Mapear chave para page_id (simula endereçamento por pagina) */
    uint64_t page_id = key / (uint64_t)(2 * tree->t - 1);
    bufferpool_mark_dirty(tree, page_id);

    if (tree->root->num_keys == 2 * tree->t - 1) {
        BTreeNode *s = create_node(tree->t, false);
        s->children[0] = tree->root;
        tree->root = s;
        btree_split_child(tree, s, 0);
        btree_insert_non_full(tree, s, key, value);
    } else {
        btree_insert_non_full(tree, tree->root, key, value);
    }
}

void btree_insert_mt(BTree *tree, uint64_t key, uint64_t value) {
    pthread_rwlock_wrlock(&tree->rwlock);
    btree_insert(tree, key, value);
    pthread_rwlock_unlock(&tree->rwlock);
}

/* ================================================================== */
/* Delete simplificado                                                 */
/* Busca a chave na folha e remove por shift.                          */
/* Sem rebalanceamento — aceitavel para benchmark academico pois o     */
/* foco e medir I/O e WAF, nao corretude estrutural apos delecoes.     */
/* ================================================================== */

static int btree_delete_from_node(BTreeNode *node, uint64_t key) {
    int i = 0;
    while (i < node->num_keys && key > node->keys[i]) i++;

    if (node->is_leaf) {
        if (i < node->num_keys && node->keys[i] == key) {
            for (int j = i; j < node->num_keys - 1; j++) {
                node->keys[j]   = node->keys[j + 1];
                node->values[j] = node->values[j + 1];
            }
            node->num_keys--;
            return 1;
        }
        return 0;
    }

    /* Se a chave esta neste no interno, delegar para a subarvore */
    if (i < node->num_keys && node->keys[i] == key) {
        /* Substituir pela chave predecessora (maior chave da subarvore esquerda) */
        BTreeNode *pred = node->children[i];
        while (!pred->is_leaf) pred = pred->children[pred->num_keys];
        node->keys[i]   = pred->keys[pred->num_keys - 1];
        node->values[i] = pred->values[pred->num_keys - 1];
        return btree_delete_from_node(node->children[i], node->keys[i]);
    }

    return btree_delete_from_node(node->children[i], key);
}

void btree_delete(BTree *tree, uint64_t key) {
    pthread_rwlock_wrlock(&tree->rwlock);
    if (tree->root) {
        btree_delete_from_node(tree->root, key);
        uint64_t page_id = key / (uint64_t)(2 * tree->t - 1);
        bufferpool_mark_dirty(tree, page_id);
        atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);
    }
    pthread_rwlock_unlock(&tree->rwlock);
}

/* ================================================================== */
/* Criar / liberar                                                     */
/* ================================================================== */

BTree* btree_create(int t, const char *data_dir) {
    BTree *tree = (BTree*)malloc(sizeof(BTree));
    tree->t    = t;
    tree->root = create_node(t, true);
    pthread_rwlock_init(&tree->rwlock, NULL);

    /* Preparar buffer alinhado para O_DIRECT */
    tree->aligned_buf = alloc_aligned(4096, 4096);
    if (tree->aligned_buf) {
        memset(tree->aligned_buf, 0, 4096);
        ((char*)tree->aligned_buf)[0] = 1;
    }

    /* Abrir arquivo de simulacao de disco no diretorio especificado */
    char path[512];
    snprintf(path, sizeof(path), "%s/btree_disk_sim.dat", data_dir);
    tree->data_path = strdup(path);
    tree->fd = open_direct(path);

    /* Inicializar buffer pool */
    memset(&tree->pool, 0, sizeof(BufferPool));

    return tree;
}

static void free_node(BTreeNode *node) {
    if (node) {
        if (!node->is_leaf) {
            for (int i = 0; i <= node->num_keys; i++) free_node(node->children[i]);
        }
        free(node->keys);
        free(node->values);
        free(node->children);
        free(node);
    }
}

void btree_free(BTree *tree) {
    if (!tree) return;
    free_node(tree->root);
    pthread_rwlock_destroy(&tree->rwlock);
    if (tree->fd != -1) close_direct(tree->fd);
    if (tree->aligned_buf) free_aligned(tree->aligned_buf);
    if (tree->data_path) free(tree->data_path);
    free(tree);
}
