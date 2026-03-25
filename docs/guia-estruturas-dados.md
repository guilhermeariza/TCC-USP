> [Voltar ao projeto](../README.md) · [Contexto IA](../CLAUDE.md)

# Guia Didatico: B-Tree, B+Tree e LSM-Tree em C

**Para quem:** Desenvolvedor backend (Kotlin/JVM) que precisa explicar estas implementacoes na apresentacao do TCC.

---

## Antes de Comecar: C vs Kotlin — O Que Muda?

Se voce vem do mundo Kotlin/JVM, algumas coisas em C vao parecer estranhas. Aqui vai um mapa mental rapido:

| Conceito Kotlin/JVM | Equivalente em C | No nosso codigo |
|---|---|---|
| `class Node(val keys: List<Long>)` | `struct` + `malloc` | `BTreeNode`, `BPTreeNode`, `MemNode` |
| Garbage Collector | `malloc()` / `free()` manual | `free_node()`, `mn_free()` |
| `synchronized {}` | `pthread_rwlock_t` | `rdlock` para leitura, `wrlock` para escrita |
| `FileOutputStream` | `open()` + `write()` com `O_DIRECT` | `open_direct()`, `write_direct()`, `read_direct()` |
| `HashMap<K, V>` | Arvore binaria manual | MemTable da LSM-Tree |
| `AtomicLong` | `atomic_fetch_add` | Contadores de WAF |
| `null` | `NULL` | Ponteiros nulos |

**A grande diferenca:** Em C, voce gerencia memoria manualmente e fala diretamente com o hardware. Nao tem JVM intermediando. Isso e exatamente o ponto do micro-benchmark — medir I/O *puro*, sem camadas de abstracao.

---

## 1. B-Tree — O "Indice de Livro"

### Analogia

Pense na B-Tree como o **indice de um livro tecnico**. Cada "pagina do indice" (no) tem varias entradas ordenadas, e cada entrada aponta para uma sub-secao mais detalhada (no filho). Voce nunca precisa ler o livro inteiro — vai refinando a busca a cada nivel.

No mundo backend, e o que o PostgreSQL usa por baixo quando voce faz `CREATE INDEX`.

### Estrutura em Memoria

```
              [30 | 60]              <- raiz (no interno)
             /    |    \
      [10|20]  [40|50]  [70|80]     <- folhas (tambem guardam valores!)
```

Cada no tem:
- **keys[]** — chaves ordenadas (como as colunas indexadas)
- **values[]** — valores associados (como o rowid no PostgreSQL)
- **children[]** — ponteiros para nos filhos
- **num_keys** — quantas chaves estao ocupadas
- **t** — "grau minimo" (controla a largura da arvore)

Em C, isso e um `struct`:

```c
// Pense nisso como uma data class do Kotlin:
// data class BTreeNode(val keys: LongArray, val values: LongArray,
//                      val children: Array<BTreeNode?>, var numKeys: Int)

typedef struct BTreeNode {
    int t;                    // grau minimo
    uint64_t *keys;           // array de chaves (alocado com malloc)
    uint64_t *values;         // array de valores
    struct BTreeNode **children; // array de ponteiros para filhos
    int num_keys;             // chaves atualmente no no
    bool is_leaf;             // folha ou interno?
} BTreeNode;
```

**Capacidade:** Cada no tem no maximo `2t - 1` chaves. No nosso benchmark, `t = 50`, entao cada no cabe ate 99 chaves. Quando lota, faz **split**.

### Operacoes Principais

#### Busca — `btree_search(tree, key, seed)`

```
Equivalente Kotlin:  fun search(key: Long): Long?
```

A busca funciona como uma busca binaria em multiplos niveis:

1. Comeca na raiz
2. Percorre as chaves do no ate achar a posicao correta
3. Se achou a chave, retorna o valor
4. Se e folha e nao achou, retorna NULL
5. Se e no interno, desce para o filho correto e repete

```c
// Simplificado — a logica real esta em btree_search_node()
static uint64_t* btree_search_node(BTreeNode *node, uint64_t key) {
    int i = 0;
    while (i < node->num_keys && key > node->keys[i]) i++;  // acha posicao

    if (i < node->num_keys && key == node->keys[i])
        return &node->values[i];   // achou!

    if (node->is_leaf) return NULL; // nao existe

    return btree_search_node(node->children[i], key); // desce um nivel
}
```

**Complexidade:** O(log n) — mesma ideia do `TreeMap` do Java/Kotlin.

**Detalhe do benchmark:** Antes de buscar em memoria, o codigo faz uma leitura real de 4KB do disco (`simulate_disk_read`). Isso simula o que um SGBD real faria — ler a pagina do disco para o buffer pool. Sem isso, a busca seria puramente em RAM e nao mediria I/O.

#### Insercao — `btree_insert(tree, key, value)`

```
Equivalente Kotlin:  fun insert(key: Long, value: Long)
```

A insercao tem dois casos:

**Caso 1 — Cabe no no:**
Igual a inserir num array ordenado. Desloca os elementos maiores para a direita e coloca a chave nova.

**Caso 2 — No esta cheio (split):**
Quando um no atinge `2t - 1` chaves, ele precisa se dividir:

```
ANTES do split (t=3, max 5 chaves):
    [10 | 20 | 30 | 40 | 50]

DEPOIS do split:
         [30]            <- mediana sobe pro pai
        /    \
  [10|20]  [40|50]       <- no original e novo no
```

A mediana (chave do meio) sobe para o pai. Se o pai tambem estiver cheio, o split propaga para cima — em ultimo caso, uma nova raiz e criada, e a arvore cresce em altura.

```c
// Em Kotlin seria algo como:
// if (node.keys.size >= 2*t - 1) {
//     val (median, newNode) = node.split()
//     parent.insertKey(median, newNode)
// }
```

**Buffer Pool — Por que importa:**

Sem buffer pool (versao antiga), cada insert = 1 escrita de 4KB no disco. WAF = 4096/16 = 256. Absurdo.

Com buffer pool (versao atual), multiplos inserts na mesma "pagina logica" compartilham uma unica escrita:

```c
// Marca a pagina como suja. So escreve no disco quando o pool enche.
static void bufferpool_mark_dirty(BTree *tree, uint64_t page_id) {
    // Se a pagina ja esta marcada como suja, nao faz nada (economia!)
    // Se o pool encheu (64 paginas), faz flush de tudo pro disco
    // Senao, marca e segue
}
```

Pense no buffer pool como um **write-back cache**: acumula escritas sujas e despeja de uma vez. E exatamente o que o PostgreSQL faz com `shared_buffers`.

#### Delete — `btree_delete(tree, key)`

Nossa implementacao e simplificada: encontra a chave na folha e remove por shift (desloca tudo para a esquerda). **Nao faz rebalanceamento** — isso e aceitavel para o benchmark porque o foco e medir I/O, nao garantir propriedades estruturais apos delecoes massivas.

---

## 2. B+Tree — A "Evolucao com Lista Encadeada"

### Analogia

Se a B-Tree e um indice de livro, a B+Tree e um **indice de livro onde todas as respostas estao numa tabela no final**, e as paginas do indice so tem numeros que te guiam ate la. Alem disso, a tabela final tem as paginas ligadas em sequencia — voce pode "folhear" de uma para a proxima sem voltar ao indice.

No mundo real: InnoDB (MySQL), SQLite e a maioria dos SGBDs relacionais usam B+Tree.

### Diferenca Chave vs B-Tree

| | B-Tree | B+Tree |
|---|---|---|
| **Onde ficam os valores?** | Em todos os nos | **So nas folhas** |
| **Nos internos** | Chaves + valores + filhos | **So chaves + filhos** (guias) |
| **Folhas ligadas?** | Nao | **Sim (lista duplamente encadeada)** |
| **Range scan** | Precisa de travessia in-order | **Percorre a lista de folhas** |

Visualmente:

```
B-Tree:                          B+Tree:
     [30=v1 | 60=v2]                 [30 | 60]        <- so guias
     /    |    \                     /    |    \
  [10=a]  [40=b]  [70=c]     [10=a|20=b] [30=c|40=d] [60=e|70=f]
                                   |-------->|---------->|
                                   lista encadeada de folhas
```

### Estrutura em C

```c
typedef struct BPTreeNode {
    int t;
    bool is_leaf;
    int num_keys;
    uint64_t *keys;
    uint64_t *values;       // NULL em nos internos (so folhas tem!)
    struct BPTreeNode **children;  // NULL em folhas
    struct BPTreeNode *next; // proxima folha (lista encadeada)
    struct BPTreeNode *prev; // folha anterior
} BPTreeNode;
```

Note: `values` e `children` sao **mutuamente exclusivos**. Folhas tem valores, internos tem filhos. Em Kotlin seria uma sealed class:

```kotlin
sealed class BPNode {
    data class Internal(val keys: LongArray, val children: List<BPNode>)
    data class Leaf(val keys: LongArray, val values: LongArray,
                    var next: Leaf?, var prev: Leaf?)
}
```

### Split na B+Tree — A Diferenca Sutil

Na B-Tree, quando faz split, a mediana **sobe** para o pai e e **removida** do no original.

Na B+Tree, depende:
- **Split de folha:** a mediana e **COPIADA** para o pai (a folha mantem a chave, porque valores so existem nas folhas)
- **Split de no interno:** a mediana e **MOVIDA** para o pai (igual a B-Tree)

```c
// Split de folha: mediana COPIADA
static SplitResult split_leaf(BPTreeNode *leaf, int t) {
    // ...cria nova folha, copia metade superior...

    // A chave e COPIADA — a folha nova comeca com ela
    res.promoted_key = new_leaf->keys[0];

    // Manter lista encadeada: leaf -> new_leaf -> leaf.next
    new_leaf->next = leaf->next;
    new_leaf->prev = leaf;
    if (leaf->next) leaf->next->prev = new_leaf;
    leaf->next = new_leaf;

    return res;
}
```

### Range Scan — A Grande Vantagem

Esta e a razao de existir da B+Tree. Para escanear um intervalo [start, end]:

1. Desce ate a folha que contem `start` (O(log n))
2. **Percorre a lista encadeada de folhas** ate `end` (O(k) onde k = resultados)

```c
BPRangeResult bptree_range_scan(BPTree *tree, uint64_t start, uint64_t end,
                                 unsigned int *seed) {
    // 1. Acha a folha de start
    BPTreeNode *leaf = find_leaf(tree->root, start);

    // 2. Percorre folhas sequencialmente
    while (leaf) {
        simulate_disk_read(tree, seed); // cada folha = 1 pagina de disco
        for (int i = 0; i < leaf->num_keys; i++) {
            if (leaf->keys[i] > end) return result;  // passou do fim
            if (leaf->keys[i] >= start) {
                // adiciona ao resultado
            }
        }
        leaf = leaf->next;  // proxima folha via lista encadeada!
    }
}
```

Em Kotlin, seria como ter uma `LinkedList` de blocos ordenados que voce percorre sequencialmente. Isso e muito eficiente em disco porque as leituras sao **sequenciais** (pagina apos pagina), que e o padrao de acesso mais rapido em SSDs.

Na B-Tree tradicional, um range scan precisa de **travessia in-order** (subir e descer na arvore), que gera acessos aleatorios — muito mais lento.

---

## 3. LSM-Tree — O "Append-Only Log"

### Analogia

Pense na LSM-Tree como uma **caixa de entrada de email**:

1. Emails novos caem numa **caixa temporaria na memoria** (MemTable) — rapido de adicionar
2. Quando a caixa enche, voce **arquiva tudo de uma vez** num arquivo ordenado no disco (SSTable) — escrita sequencial
3. Para buscar, voce olha primeiro a caixa atual, depois os arquivos mais recentes ate os mais antigos

No mundo backend: e o que RocksDB, Cassandra, LevelDB e HBase usam por baixo. Se voce ja usou Kafka, o conceito de "append-only log" e similar.

### Estrutura

```
MemTable (em memoria):          SSTables (em disco):

    BST (arvore binaria)        sst_000005.sst  <- mais recente
        30                      sst_000004.sst
       / \                      sst_000003.sst
      10  50                    sst_000002.sst
     / \    \                   sst_000001.sst
    5  20   70                  sst_000000.sst  <- mais antigo
```

Em C:

```c
// MemTable = arvore binaria simples (como um TreeMap sem balanceamento)
typedef struct MemNode {
    uint64_t key;
    uint64_t value;
    int is_tombstone;         // marcador de delecao (soft delete)
    struct MemNode *left, *right;
} MemNode;

// SSTable = arquivo binario ordenado no disco
typedef struct SSTInfo {
    char path[512];           // caminho do arquivo
    uint64_t min_key;         // menor chave (filtro rapido)
    uint64_t max_key;         // maior chave (filtro rapido)
    int entry_count;          // total de entradas
    struct SSTInfo *next;     // lista encadeada (mais recente primeiro)
} SSTInfo;

// A arvore LSM completa
typedef struct LSMTree {
    MemNode  *memtable_root;  // MemTable atual
    size_t    size;           // entradas na MemTable
    size_t    threshold;      // quando fazer flush (1000 no benchmark)
    char     *data_dir;       // diretorio dos SSTables
    // ...locks e contadores...
} LSMTree;
```

### Operacoes Principais

#### Insercao — `lsm_insert(tree, key, value)`

```
Equivalente Kotlin:  fun insert(key: Long, value: Long)
```

A insercao e *absurdamente simples* — e por isso que LSM-Trees sao rapidas para escrita:

1. Insere na MemTable (BST em memoria) — O(log n)
2. Se MemTable atingiu o threshold, faz **flush** para disco

```c
void lsm_insert(LSMTree* t, uint64_t k, uint64_t v) {
    // Insere na arvore binaria em memoria
    t->memtable_root = mn_insert(t->memtable_root, k, v, 0, &t->size);

    // MemTable cheia? Flush pro disco!
    if (t->size >= t->threshold) {
        lsm_flush(t);  // escreve tudo ordenado num SSTable
    }
}
```

**Nenhuma leitura de disco necessaria.** Isso e a vantagem fundamental da LSM: escrita = append em memoria, depois dump sequencial. Compare com a B-Tree, que precisa encontrar o no correto (potencialmente lendo paginas do disco) antes de inserir.

#### Flush — `lsm_flush(tree)`

O flush e o momento em que a MemTable vira um SSTable no disco:

1. Percorre a BST **in-order** (produz chaves ordenadas)
2. Serializa cada entrada como `SSTEntry` (24 bytes binario)
3. Escreve em blocos de 16KB via O_DIRECT
4. Registra min/max key no indice (para pular SSTables irrelevantes na busca)
5. Limpa a MemTable

```c
// Cada entrada no disco (24 bytes, alinhado):
typedef struct {
    uint64_t key;          // 8 bytes
    uint64_t value;        // 8 bytes
    uint32_t is_tombstone; // 4 bytes (marcador de delecao)
    uint32_t _padding;     // 4 bytes (alinhamento)
} SSTEntry;
```

O formato binario e importante: a versao anterior usava texto (`fprintf`/`fscanf`), que e ordens de magnitude mais lento. Binario = `memcpy` direto, sem parsing.

#### Busca — `lsm_search(tree, key)`

A busca e mais complexa (e mais lenta) que na B-Tree — esse e o **trade-off** fundamental:

```
1. Busca na MemTable (rapido, tudo em RAM)
   |
   v
2. Se nao achou, percorre SSTables do mais recente ao mais antigo:
   a) Verifica min/max key do SSTable (filtro rapido - pula se fora do range)
   b) Abre arquivo via O_DIRECT
   c) Le paginas de 4KB e faz busca linear nas entradas
   d) Se achou (e nao e tombstone), retorna
   |
   v
3. Se nenhum SSTable tem a chave, retorna NULL
```

```c
uint64_t* lsm_search(LSMTree* t, uint64_t k) {
    // 1. MemTable (O(log n) em RAM)
    MemNode* cur = t->memtable_root;
    while (cur) {
        if (k == cur->key) return cur->is_tombstone ? NULL : (uint64_t*)0x1;
        else if (k < cur->key) cur = cur->left;
        else cur = cur->right;
    }

    // 2. SSTables — do mais recente ao mais antigo
    SSTInfo *info = t->sst_list;
    while (info) {
        // Filtro min/max: pula SSTable se chave esta fora do range
        if (k < info->min_key || k > info->max_key) {
            info = info->next;
            continue;
        }

        // Abre e busca no arquivo (I/O real via O_DIRECT)
        // ... le paginas de 4KB, busca SSTEntry com key == k ...

        info = info->next;
    }
    return NULL;  // nao encontrado em nenhum lugar
}
```

**Por que e lento?** No pior caso, precisa abrir e ler TODOS os SSTables. Sistemas reais (RocksDB) usam **Bloom Filters** para eliminar 99%+ das buscas negativas sem abrir o arquivo. Nossa implementacao nao tem isso — e uma limitacao declarada.

#### Delete — Tombstones

LSM-Trees nao apagam fisicamente. Elas inserem um **tombstone** (marcador de delecao):

```c
void lsm_delete(LSMTree* t, uint64_t k) {
    // Insere com is_tombstone = 1. Nao remove nada!
    t->memtable_root = mn_insert(t->memtable_root, k, 0, 1, &t->size);
}
```

Na busca, se encontrar um tombstone, retorna NULL (como se nao existisse). Os dados fisicos so desaparecem durante **compaction** — que nossa implementacao nao tem (outra limitacao).

Em Kotlin, seria como fazer soft delete:

```kotlin
// Em vez de: map.remove(key)
// Faz: map[key] = DeletedMarker
```

---

## 4. Comparacao Visual das Tres Estruturas

```
ESCRITA (insert):

B-Tree:    Busca no correto -> insere -> (split se cheio) -> marca pagina suja
           I/O: 1 leitura simulada + 1 escrita batched (via buffer pool)

B+Tree:    Igual B-Tree, mas valores so nas folhas
           I/O: mesmo perfil

LSM-Tree:  Insere na MemTable (RAM) -> (flush se cheia)
           I/O: 0 durante insert, escrita sequencial durante flush

---

LEITURA (search):

B-Tree:    1 leitura de pagina + busca O(log n) em memoria
           I/O: 1 read de 4KB

B+Tree:    Igual B-Tree para busca pontual
           I/O: 1 read de 4KB

LSM-Tree:  Busca MemTable -> busca SSTables (varios arquivos)
           I/O: 0 a N reads de 4KB (N = numero de SSTables)

---

RANGE SCAN:

B-Tree:    Travessia in-order (sobe e desce na arvore)
           I/O: acessos aleatorios

B+Tree:    Acha primeira folha + percorre lista encadeada
           I/O: leituras sequenciais (muito melhor!)

LSM-Tree:  Precisa mergear resultados de todos os SSTables
           I/O: leitura de multiplos arquivos
```

---

## 5. Conceitos do Benchmark que Voce Precisa Explicar

### WAF (Write Amplification Factor)

```
WAF = bytes fisicos escritos no disco / bytes logicos da aplicacao
```

- **Ideal:** WAF = 1.0 (cada byte util = 1 byte no disco)
- **B-Tree sem buffer pool:** WAF = 256 (escrevia pagina de 4KB para 16 bytes uteis)
- **B-Tree com buffer pool:** WAF = 3-80 (batching de escritas na mesma pagina)
- **LSM-Tree:** WAF ~1.x (escrita sequencial, quase 1:1)

O codigo mede isso com dois contadores atomicos:

```c
// Incrementado a cada insert/delete (16 bytes por operacao)
atomic_fetch_add(&logical_bytes_written, sizeof(uint64_t) * 2);  // 16 bytes

// Incrementado a cada escrita real no disco (4KB ou 16KB por vez)
atomic_fetch_add(&physical_bytes_written, 4096);  // ou buf_size
```

### O_DIRECT — Por Que Usamos

O sistema operacional tem um **page cache** que armazena dados lidos/escritos em RAM. Isso mascara o desempenho real do disco.

`O_DIRECT` desabilita esse cache: toda leitura e escrita vai direto para o SSD. E como desligar o "turbo" da JVM para medir o hardware puro.

```c
// Linux: open com O_DIRECT
int fd = open(path, O_RDWR | O_CREAT | O_DIRECT, 0644);

// Windows: CreateFile com FILE_FLAG_NO_BUFFERING
HANDLE h = CreateFile(path, ..., FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, ...);
```

**Restricao:** buffers devem ser alinhados a 4KB (`aligned_alloc(4096, size)`).

### Threading — rwlock vs mutex

A versao anterior usava `pthread_mutex_t` (exclusao mutua total). Com 8 threads, todas serializadas — sem concorrencia real.

A versao atual usa `pthread_rwlock_t`:

```c
// Leitura: multiplas threads simultaneas (READ lock)
pthread_rwlock_rdlock(&tree->rwlock);   // varias threads podem entrar
// ... busca em memoria ...
pthread_rwlock_unlock(&tree->rwlock);

// Escrita: exclusiva (WRITE lock)
pthread_rwlock_wrlock(&tree->rwlock);   // so uma thread por vez
// ... insercao/delecao ...
pthread_rwlock_unlock(&tree->rwlock);
```

Equivalente Kotlin:

```kotlin
// Antes (mutex): synchronized(tree) { ... }  <- tudo serializado
// Depois (rwlock):
val lock = ReentrantReadWriteLock()
lock.read { /* multiplos leitores */ }
lock.write { /* escritor exclusivo */ }
```

---

## 6. Resumo para a Apresentacao

> "O micro-benchmark implementa tres estruturas de dados em C puro, usando I/O direto (O_DIRECT) para medir o desempenho real em SSD NVMe, sem interferencia do cache do sistema operacional."

> "A **B-Tree** armazena chaves e valores em todos os nos. E otimizada para leitura pontual: O(log n) com poucas paginas de disco."

> "A **B+Tree** mantem valores apenas nas folhas, que sao ligadas em lista encadeada. Isso a torna ideal para **range scans** — basta percorrer as folhas sequencialmente."

> "A **LSM-Tree** separa escrita (rapida, em memoria) de leitura (mais lenta, em disco). Escritas vao para uma MemTable em RAM; quando cheia, e despejada como um arquivo ordenado (SSTable). Leituras precisam consultar a MemTable e potencialmente todos os SSTables."

> "O **Write Amplification Factor** mede quanto I/O extra cada estrutura gera. Com buffer pool, a B-Tree tem WAF entre 3 e 80. A LSM-Tree fica proximo de 1, pois suas escritas sao sequenciais e compactas."

> "Usamos **read-write locks** para permitir leituras concorrentes (importante para workloads read-heavy como YCSB C) enquanto escritas continuam exclusivas."
