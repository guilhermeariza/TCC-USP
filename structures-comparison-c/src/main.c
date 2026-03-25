#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <getopt.h>
#include "btree.h"
#include "bptree.h"
#include "lsm.h"
#include "util.h"

/* ================================================================== */
/* Contadores globais WAF (definidos aqui, extern nos headers)         */
/* ================================================================== */
_Atomic uint64_t physical_bytes_written = 0;
_Atomic uint64_t logical_bytes_written  = 0;

/* ================================================================== */
/* Configuracao de workload                                            */
/* ================================================================== */

typedef enum { ST_BTREE = 0, ST_BPTREE = 1, ST_LSM = 2 } StructType;
static const char *STRUCT_NAMES[] = {"btree", "bptree", "lsm"};

typedef struct {
    int read_pct;     /* Porcentagem de leituras pontuais */
    int update_pct;   /* Porcentagem de atualizacoes */
    int insert_pct;   /* Porcentagem de insercoes */
    int scan_pct;     /* Porcentagem de range scans */
    int rmw_pct;      /* Porcentagem de read-modify-write */
    int scan_length;  /* Comprimento do range scan (Workload E) */
    char name;        /* 'A', 'B', 'C', 'D', 'E', 'F' */
} WorkloadConfig;

static WorkloadConfig WORKLOADS[] = {
    /* A: Update heavy  */ {50,  50,  0,  0,  0,  0,   'A'},
    /* B: Read mostly   */ {95,   5,  0,  0,  0,  0,   'B'},
    /* C: Read only     */ {100,  0,  0,  0,  0,  0,   'C'},
    /* D: Read latest   */ {95,   0,  5,  0,  0,  0,   'D'},
    /* E: Range scan    */ { 0,   0,  5, 95,  0, 100,  'E'},
    /* F: Read-mod-write*/ {50,   0,  0,  0, 50,  0,   'F'},
};
#define NUM_WORKLOADS 6

/* ================================================================== */
/* Argumentos de thread para benchmark                                 */
/* ================================================================== */

typedef struct {
    int thread_id;
    int ops_start;
    int ops_end;
    void *structure;
    StructType stype;
    WorkloadConfig *config;
    LatencyHist latencies;
    unsigned int seed;
    uint64_t key_range;
    _Atomic uint64_t *latest_key; /* Para Workload D */
    ZipfianGen zipf;
} WorkerArg;

/* ================================================================== */
/* Configuracao global do benchmark                                    */
/* ================================================================== */

typedef struct {
    char data_dir[512];
    char csv_path[512];
    int  n_records;
    int  n_threads;
    int  warmup_ops;
    char workload;          /* 'a'-'f' ou '*' para todos */
} BenchConfig;

/* ================================================================== */
/* Operacoes genericas por tipo de estrutura                           */
/* ================================================================== */

static void do_insert(void *s, StructType t, uint64_t key, uint64_t value) {
    switch (t) {
        case ST_BTREE:  btree_insert_mt((BTree*)s, key, value); break;
        case ST_BPTREE: bptree_insert_mt((BPTree*)s, key, value); break;
        case ST_LSM:    lsm_insert((LSMTree*)s, key, value); break;
    }
}

static uint64_t* do_search(void *s, StructType t, uint64_t key, unsigned int *seed) {
    switch (t) {
        case ST_BTREE:  return btree_search((BTree*)s, key, seed);
        case ST_BPTREE: return bptree_search((BPTree*)s, key, seed);
        case ST_LSM:    return lsm_search((LSMTree*)s, key);
    }
    return NULL;
}

static void __attribute__((unused)) do_delete(void *s, StructType t, uint64_t key) {
    switch (t) {
        case ST_BTREE:  btree_delete((BTree*)s, key); break;
        case ST_BPTREE: bptree_delete((BPTree*)s, key); break;
        case ST_LSM:    lsm_delete((LSMTree*)s, key); break;
    }
}

static void do_range_scan(void *s, StructType t, uint64_t start, int length, unsigned int *seed) {
    uint64_t end = start + (uint64_t)length;
    switch (t) {
        case ST_BTREE: {
            /* B-Tree nao tem range scan eficiente — busca individual */
            for (uint64_t k = start; k < end; k++) {
                btree_search((BTree*)s, k, seed);
            }
            break;
        }
        case ST_BPTREE: {
            BPRangeResult res = bptree_range_scan((BPTree*)s, start, end, seed);
            bptree_range_free(&res);
            break;
        }
        case ST_LSM: {
            /* LSM nao tem range scan otimizado — busca individual */
            for (uint64_t k = start; k < end; k++) {
                lsm_search((LSMTree*)s, k);
            }
            break;
        }
    }
}

/* ================================================================== */
/* Worker thread para workload generico                                */
/* ================================================================== */

static void* workload_worker(void *arg) {
    WorkerArg *w = (WorkerArg*)arg;
    WorkloadConfig *cfg = w->config;

    for (int i = w->ops_start; i < w->ops_end; i++) {
        int roll = rand_r(&w->seed) % 100;
        uint64_t key;
        double t0, t1;

        /* Selecionar chave conforme distribuicao */
        if (cfg->name == 'D') {
            /* Workload D: leituras tendem para chaves mais recentes */
            if (roll < cfg->read_pct) {
                uint64_t latest = atomic_load(w->latest_key);
                key = (latest > 0) ? (latest - (uint64_t)(rand_r(&w->seed) % (latest < 100 ? (unsigned int)latest + 1 : 100))) : 0;
            } else {
                key = atomic_fetch_add(w->latest_key, 1);
            }
        } else {
            key = zipf_next(&w->zipf);
        }

        t0 = get_time_sec();

        if (roll < cfg->read_pct) {
            do_search(w->structure, w->stype, key, &w->seed);
        } else if (roll < cfg->read_pct + cfg->update_pct) {
            do_insert(w->structure, w->stype, key, (uint64_t)i);
        } else if (roll < cfg->read_pct + cfg->update_pct + cfg->insert_pct) {
            do_insert(w->structure, w->stype, key, (uint64_t)i);
        } else if (roll < cfg->read_pct + cfg->update_pct + cfg->insert_pct + cfg->scan_pct) {
            do_range_scan(w->structure, w->stype, key, cfg->scan_length, &w->seed);
        } else {
            /* Read-Modify-Write (Workload F):
             * Nao dereferenciamos o ponteiro retornado pois pode ser invalido
             * (LSM retorna ponteiro fake, B-Tree pode ter race condition apos unlock).
             * O benchmark mede a latencia do padrao read+write combinado. */
            do_search(w->structure, w->stype, key, &w->seed);
            do_insert(w->structure, w->stype, key, (uint64_t)i);
        }

        t1 = get_time_sec();
        lat_record(&w->latencies, t1 - t0);
    }
    return NULL;
}

/* ================================================================== */
/* Criar e destruir estrutura                                          */
/* ================================================================== */

static void* create_structure(StructType stype, int t_degree, const char *data_dir) {
    switch (stype) {
        case ST_BTREE:  return btree_create(t_degree, data_dir);
        case ST_BPTREE: return bptree_create(t_degree, data_dir);
        case ST_LSM: {
            char lsm_dir[512];
            snprintf(lsm_dir, sizeof(lsm_dir), "%s/lsm_data", data_dir);
            ensure_dir(lsm_dir);
            return lsm_create(1000, lsm_dir);
        }
    }
    return NULL;
}

static void free_structure(void *s, StructType stype) {
    switch (stype) {
        case ST_BTREE:  btree_free((BTree*)s); break;
        case ST_BPTREE: bptree_free((BPTree*)s); break;
        case ST_LSM:    lsm_free((LSMTree*)s); break;
    }
}

/* ================================================================== */
/* Executar um workload completo para uma estrutura                    */
/* ================================================================== */

static void run_workload(StructType stype, WorkloadConfig *wl, BenchConfig *cfg) {
    int n = cfg->n_records;
    int nthreads = cfg->n_threads;

    printf("\n--- %s / Workload %c (N=%d, T=%d) ---\n",
           STRUCT_NAMES[stype], wl->name, n, nthreads);

    /* 1. Criar estrutura */
    void *structure = create_structure(stype, 64, cfg->data_dir);
    if (!structure) {
        fprintf(stderr, "Erro ao criar estrutura %s\n", STRUCT_NAMES[stype]);
        return;
    }

    /* 2. Fase de carga: inserir n registros sequencialmente */
    printf("  Carregando %d registros...\n", n);
    double load_start = get_time_sec();
    for (int i = 0; i < n; i++) {
        do_insert(structure, stype, (uint64_t)i, (uint64_t)i);
    }
    double load_end = get_time_sec();
    printf("  Carga: %.2f s (%.0f ops/sec)\n", load_end - load_start,
           (double)n / (load_end - load_start));

    /* 3. Warmup (sem medicao) */
    if (cfg->warmup_ops > 0) {
        printf("  Warmup: %d ops...\n", cfg->warmup_ops);
        unsigned int wseed = 42;
        ZipfianGen wz;
        zipf_init(&wz, (uint64_t)n, 0.99, wseed);
        for (int i = 0; i < cfg->warmup_ops; i++) {
            uint64_t key = zipf_next(&wz);
            do_search(structure, stype, key, &wseed);
        }
    }

    /* 4. Reset contadores WAF */
    physical_bytes_written = 0;
    logical_bytes_written  = 0;

    /* 5. Executar workload com threads */
    _Atomic uint64_t latest_key = (uint64_t)n;
    pthread_t *threads = (pthread_t*)malloc(sizeof(pthread_t) * nthreads);
    WorkerArg *wargs   = (WorkerArg*)malloc(sizeof(WorkerArg) * nthreads);
    int ops_per_thread = n / nthreads;

    for (int i = 0; i < nthreads; i++) {
        wargs[i].thread_id  = i;
        wargs[i].ops_start  = i * ops_per_thread;
        wargs[i].ops_end    = (i == nthreads - 1) ? n : (i + 1) * ops_per_thread;
        wargs[i].structure  = structure;
        wargs[i].stype      = stype;
        wargs[i].config     = wl;
        wargs[i].seed       = (unsigned int)(i * 7919 + 31);
        wargs[i].key_range  = (uint64_t)n;
        wargs[i].latest_key = &latest_key;
        lat_init(&wargs[i].latencies, (size_t)(wargs[i].ops_end - wargs[i].ops_start));
        zipf_init(&wargs[i].zipf, (uint64_t)n, 0.99, wargs[i].seed);
    }

    printf("  Executando %d operacoes com %d threads...\n", n, nthreads);
    double run_start = get_time_sec();

    for (int i = 0; i < nthreads; i++) {
        pthread_create(&threads[i], NULL, workload_worker, &wargs[i]);
    }
    for (int i = 0; i < nthreads; i++) {
        pthread_join(threads[i], NULL);
    }

    double run_end = get_time_sec();
    double elapsed = run_end - run_start;

    /* 5.1 Flush final antes de calcular WAF (corrige artefatos) */
    if (stype == ST_BTREE)  btree_flush_pool((BTree*)structure);
    if (stype == ST_BPTREE) bptree_flush_pool((BPTree*)structure);
    if (stype == ST_LSM)    lsm_force_flush((LSMTree*)structure);

    /* 6. Merge histogramas de latencia */
    LatencyHist merged;
    lat_init(&merged, (size_t)n);
    for (int i = 0; i < nthreads; i++) {
        lat_merge(&merged, &wargs[i].latencies);
        lat_free(&wargs[i].latencies);
    }

    /* 7. Calcular metricas */
    double throughput = (double)n / elapsed;
    double avg_lat    = lat_avg(&merged) * 1e6;        /* microsegundos */
    double p50_lat    = lat_percentile(&merged, 0.50) * 1e6;
    double p95_lat    = lat_percentile(&merged, 0.95) * 1e6;
    double p99_lat    = lat_percentile(&merged, 0.99) * 1e6;
    uint64_t phys     = atomic_load(&physical_bytes_written);
    uint64_t logi     = atomic_load(&logical_bytes_written);
    double waf        = (logi > 0) ? (double)phys / (double)logi : 0.0;

    /* 8. Imprimir resultados */
    printf("  Throughput:  %.2f ops/sec\n", throughput);
    printf("  Latencia:    avg=%.1f us  p50=%.1f us  p95=%.1f us  p99=%.1f us\n",
           avg_lat, p50_lat, p95_lat, p99_lat);
    printf("  WAF:         %.2f (Phys: %lu / Log: %lu)\n",
           waf, (unsigned long)phys, (unsigned long)logi);

    /* 9. Escrever CSV */
    if (cfg->csv_path[0] != '\0') {
        FILE *csv = fopen(cfg->csv_path, "a");
        if (csv) {
            fprintf(csv, "%s,%c,%d,%d,%s,%.2f,%.1f,%.1f,%.1f,%.1f,%.2f,%lu,%lu\n",
                    STRUCT_NAMES[stype], wl->name, n, nthreads, cfg->data_dir,
                    throughput, avg_lat, p50_lat, p95_lat, p99_lat,
                    waf, (unsigned long)phys, (unsigned long)logi);
            fclose(csv);
        }
    }

    /* 10. Cleanup */
    lat_free(&merged);
    free(threads);
    free(wargs);
    free_structure(structure, stype);

    /* Limpar arquivos de dados da LSM */
    if (stype == ST_LSM) {
        char lsm_dir[512];
        snprintf(lsm_dir, sizeof(lsm_dir), "%s/lsm_data", cfg->data_dir);
        remove_dir(lsm_dir);
    }
}

/* ================================================================== */
/* Escrever cabecalho CSV                                              */
/* ================================================================== */

static void write_csv_header(const char *csv_path) {
    FILE *csv = fopen(csv_path, "w");
    if (csv) {
        fprintf(csv, "structure,workload,n,threads,data_dir,"
                     "throughput_ops_sec,avg_lat_us,p50_lat_us,p95_lat_us,p99_lat_us,"
                     "waf,phys_bytes,log_bytes\n");
        fclose(csv);
    }
}

/* ================================================================== */
/* Main                                                                */
/* ================================================================== */

static void print_usage(const char *prog) {
    printf("Uso: %s [opcoes]\n\n", prog);
    printf("Opcoes:\n");
    printf("  -d <path>    Diretorio de dados (default: .)\n");
    printf("  -n <count>   Numero de registros (default: 100000)\n");
    printf("  -w <wl>      Workload: a,b,c,d,e,f ou all (default: all)\n");
    printf("  -o <file>    Arquivo CSV de saida\n");
    printf("  -t <threads> Numero de threads (default: 8)\n");
    printf("  -u <ops>     Operacoes de warmup (default: 1000)\n");
    printf("  -h           Mostrar esta ajuda\n");
}

int main(int argc, char *argv[]) {
    BenchConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    strcpy(cfg.data_dir, ".");
    cfg.n_records  = 100000;
    cfg.n_threads  = 8;
    cfg.warmup_ops = 1000;
    cfg.workload   = '*';

    int opt;
    while ((opt = getopt(argc, argv, "d:n:w:o:t:u:h")) != -1) {
        switch (opt) {
            case 'd': strncpy(cfg.data_dir, optarg, sizeof(cfg.data_dir) - 1); break;
            case 'n': cfg.n_records  = atoi(optarg); break;
            case 'w': cfg.workload   = (strcmp(optarg, "all") == 0) ? '*' : optarg[0]; break;
            case 'o': strncpy(cfg.csv_path, optarg, sizeof(cfg.csv_path) - 1); break;
            case 't': cfg.n_threads  = atoi(optarg); break;
            case 'u': cfg.warmup_ops = atoi(optarg); break;
            case 'h': print_usage(argv[0]); return 0;
            default:  print_usage(argv[0]); return 1;
        }
    }

    printf("=============================================================\n");
    printf("  Micro-Benchmark: B-Tree vs B+Tree vs LSM-Tree\n");
    printf("  Registros: %d | Threads: %d | Warmup: %d\n",
           cfg.n_records, cfg.n_threads, cfg.warmup_ops);
    printf("  Diretorio: %s\n", cfg.data_dir);
    printf("=============================================================\n");

    /* Garantir que o diretorio de dados existe */
    ensure_dir(cfg.data_dir);

    /* Escrever cabecalho CSV */
    if (cfg.csv_path[0] != '\0') {
        write_csv_header(cfg.csv_path);
    }

    /* Executar workloads para cada estrutura */
    StructType structures[] = {ST_BTREE, ST_BPTREE, ST_LSM};
    int num_structures = 3;

    for (int s = 0; s < num_structures; s++) {
        for (int w = 0; w < NUM_WORKLOADS; w++) {
            if (cfg.workload != '*' && WORKLOADS[w].name != (cfg.workload & ~0x20)) {
                /* Converter minuscula para maiuscula: 'a' & ~0x20 = 'A' */
                continue;
            }
            run_workload(structures[s], &WORKLOADS[w], &cfg);
        }
    }

    printf("\n=============================================================\n");
    printf("  Benchmark concluido!\n");
    if (cfg.csv_path[0] != '\0') {
        printf("  Resultados salvos em: %s\n", cfg.csv_path);
    }
    printf("=============================================================\n");

    return 0;
}
