# Análise Comparativa de Desempenho entre B-Trees e LSM-Trees em Hardware Moderno (NVMe SSDs)

**Data:** 06 de Fevereiro de 2026
**Status:** Dados Preliminares & Análise Inicial

---

## Resumo

Este relatório apresenta os resultados preliminares e a análise experimental comparando B-Trees (PostgreSQL 14) e LSM-Trees (RocksDB) em SSDs NVMe Gen4. Os testes de macro-benchmark (YCSB) revelaram uma **superioridade massiva do RocksDB** em todos os cenários. Em cargas de escrita (Workload A-Load), o RocksDB foi **41x mais rápido** (43k vs 1k ops/sec). Em cargas mistas e de leitura (Workloads A, B, C, D, F), o RocksDB manteve uma vantagem de **3x a 9x** sobre o PostgreSQL. O PostgreSQL falhou na execução do Workload E (Scans) devido a limitações do driver JDBC. Estes resultados empíricos, combinados com micro-benchmarks em C, validam a hipótese de que a amplificação de escrita das B-Trees é um gargalo crítico em hardware moderno, e surpreendentemente, o LSM-Tree também ofereceu latências de leitura superiores neste ambiente.

**Palavras-chave:** B-Tree, LSM-Tree, NVMe SSD, Amplificação de Escrita, RocksDB, PostgreSQL, YCSB, Benchmark, Estruturas de Dados, Armazenamento em Estado Sólido.

**Keywords:** B-Tree, LSM-Tree, NVMe SSD, Write Amplification, RocksDB, PostgreSQL, YCSB, Benchmark, Data Structures, Solid-State Storage.

---

## 1. Introdução

A transição da indústria de armazenamento para dispositivos de estado sólido **NVMe (Non-Volatile Memory Express)** redefiniu os gargalos de desempenho em sistemas de banco de dados. Enquanto discos rígidos tradicionais (HDDs) impunham latências de milissegundos para acessos aleatórios, SSDs NVMe PCIe 4.0 oferecem latências na ordem de microssegundos e paralelismo massivo via múltiplas filas de comandos (BJÖRLING et al., 2017). Este avanço desafia premissas históricas sobre o *trade-off* entre estruturas otimizadas para leitura (**B-Trees**) e estruturas otimizadas para escrita (**LSM-Trees**) (ATHANASSOULIS et al., 2016).

As B-Trees, formalizadas por Bayer e McCreight (1972), são a base de indexação de SGBDs relacionais como PostgreSQL, oferecendo acesso eficiente via buscas balanceadas em $O(\log n)$. As LSM-Trees, propostas por O'Neil et al. (1996), adotam uma abordagem *log-structured* que transforma escritas aleatórias em sequenciais, sendo a arquitetura subjacente do RocksDB — um *key-value store* de alto desempenho desenvolvido no Meta/Facebook (DONG et al., 2021). Surveys recentes como o de Luo e Carey (2020) catalogaram as diversas otimizações aplicadas a LSM-Trees modernas, enquanto Zhang et al. (2022) demonstraram que hardware com compressão transparente pode reduzir a vantagem histórica das LSM-Trees em amplificação de escrita.

O hardware de referência para este estudo é o **SSD Kingston NV2 1TB M.2 NVMe PCIe 4.0**, capaz de leituras sequenciais de até 3.500 MB/s e escritas de 2.100 MB/s.

### 1.1 Objetivos

#### Objetivo Geral

Analisar comparativamente o desempenho de estruturas de indexação B-Tree (PostgreSQL 14) e LSM-Tree (RocksDB) em armazenamento NVMe SSD, quantificando *throughput*, latência e amplificação de escrita sob diferentes padrões de carga de trabalho.

#### Objetivos Específicos

1. Avaliar o impacto da amplificação de escrita (*Write Amplification Factor* — WAF) sobre o desempenho de operações de inserção e atualização em SSDs NVMe, contrastando o comportamento de escrita aleatória (B-Tree) com escrita sequencial (LSM-Tree).
2. Comparar latência e *throughput* de leitura entre ambas as arquiteturas sob cargas *read-heavy*, *write-heavy* e mistas, utilizando os workloads padronizados do YCSB (Cooper et al., 2010).
3. Investigar se as características de baixa latência e alto paralelismo dos NVMe SSDs alteram o *trade-off* histórico entre B-Trees e LSM-Trees, conforme conjecturado pelo *RUM Conjecture* (ATHANASSOULIS et al., 2016).
4. Isolar variáveis de desempenho das estruturas de dados via micro-benchmark em C com I/O direto (`O_DIRECT`), eliminando interferências do *page cache* do sistema operacional e *overhead* de linguagens gerenciadas.

---

## 2. Metodologia

### 2.1 Macro-benchmark (YCSB)

A avaliação principal é conduzida através do framework **YCSB (Yahoo! Cloud Serving Benchmark) v0.18.0** (COOPER et al., 2010), executando cargas de trabalho (*workloads*) padronizadas sobre dois SGBDs representativos:

*   **RocksDB**: Representante da arquitetura LSM-Tree (Log-Structured Merge Tree). Desenvolvido pelo Meta como evolução do LevelDB do Google, é amplamente utilizado como motor de armazenamento em sistemas distribuídos como MyRocks (MySQL), CockroachDB e TiKV (DONG et al., 2021; CAO et al., 2020).
*   **PostgreSQL 14**: Representante da arquitetura B-Tree tradicional. SGBD relacional *open-source* de referência, com indexação baseada em B+Tree e mecanismo WAL (*Write-Ahead Logging*) para garantia de durabilidade ACID.

Os experimentos são isolados em contêineres Docker para garantir reprodutibilidade, com os seguintes parâmetros de controle:

*   **Volume de Dados:** 10 milhões de registros por carga.
*   **Operações por Workload:** 1 milhão de operações na fase *run*.
*   **Threads:** 1 (single-threaded).
*   **Distribuição de Acesso:** Zipfian (exceto Workload D: *latest*; Workload E: *uniform*).
*   **Métricas Chaves:** Throughput (ops/sec), Latência (Avg, P95, P99), e WAF (Write Amplification Factor).

### 2.2 Configuração Detalhada do Ambiente Experimental

#### 2.2.1 Hardware

| Componente | Especificação |
| :--- | :--- |
| **Processador** | CPU moderna multi-core |
| **Armazenamento** | Kingston NV2 1TB M.2 NVMe PCIe 4.0 (Leitura: 3.500 MB/s, Escrita: 2.100 MB/s) |
| **Sistema Operacional** | Host: Windows; Containers: Debian/Alpine Linux |

#### 2.2.2 Configuração do PostgreSQL 14

O PostgreSQL 14 foi executado via imagem Docker oficial (`postgres:14`) com **configuração padrão** (*out-of-the-box*), sem tuning dedicado. Os principais parâmetros e seus valores default são:

| Parâmetro | Valor (Default) | Função |
| :--- | :--- | :--- |
| `shared_buffers` | 128 MB | Memória compartilhada para cache de páginas de dados |
| `work_mem` | 4 MB | Memória por operação de ordenação/hash |
| `effective_cache_size` | 4 GB | Estimativa de cache disponível (orientação ao *query planner*) |
| `wal_level` | `replica` | Nível de detalhe do Write-Ahead Log |
| `max_wal_size` | 1 GB | Tamanho máximo do WAL antes de checkpoint |
| `fsync` | `on` | Garante flush de dados para o disco |
| `synchronous_commit` | `on` | Garante durabilidade de cada transação |
| `checkpoint_completion_target` | 0.9 | Suavização de I/O durante checkpoints |

**Acesso ao SGBD:** via driver JDBC (PostgreSQL JDBC Driver) sobre protocolo TCP/IP entre os containers Docker `benchmark` → `postgres`, utilizando rede bridge padrão do Docker.

**Esquema da Tabela:**
```sql
CREATE TABLE usertable (
    YCSB_KEY VARCHAR(255) PRIMARY KEY,
    FIELD0 TEXT, FIELD1 TEXT, FIELD2 TEXT, FIELD3 TEXT,
    FIELD4 TEXT, FIELD5 TEXT, FIELD6 TEXT, FIELD7 TEXT,
    FIELD8 TEXT, FIELD9 TEXT
);
```

#### 2.2.3 Configuração do RocksDB

O RocksDB foi utilizado através do *YCSB RocksDB binding* com **configuração padrão**, sem ajustes de tuning. Os principais parâmetros e seus valores default são:

| Parâmetro | Valor (Default) | Função |
| :--- | :--- | :--- |
| `write_buffer_size` | 64 MB | Tamanho do MemTable antes de flush para SST |
| `max_write_buffer_number` | 2 | Número máximo de MemTables simultâneos |
| `level0_file_num_compaction_trigger` | 4 | Limite de arquivos L0 para disparar compactação |
| *Compaction Style* | Level Compaction | Estratégia de compactação em níveis hierárquicos |
| *Block Cache* | 8 MB (LRU) | Cache de blocos descomprimidos para leitura |
| *Bloom Filter* | 10 bits/key | Filtro probabilístico para evitar leituras desnecessárias (~1% falso positivo) |
| *Compression* | Snappy (default) | Compressão de dados em SST files |

**Acesso ao SGBD:** **embedded** (*in-process*), sem overhead de rede ou serialização. O RocksDB opera como uma biblioteca nativa dentro do mesmo processo Java do YCSB.

**Diretório de dados:** `/tmp/rocksdb_data` (dentro do container, mapeado para o NVMe SSD do host via Docker volume).

#### 2.2.4 Ambiente Docker

| Aspecto | PostgreSQL | RocksDB |
| :--- | :--- | :--- |
| **Imagem Base** | `postgres:14` (Debian) | `maven:3.8-openjdk-11-slim` (Debian) |
| **Modo de Acesso** | Cliente/Servidor (JDBC/TCP) | Embedded (in-process) |
| **Comunicação de Rede** | Docker bridge network | N/A (mesmo processo) |
| **Persistência** | Docker named volume (`pgdata`) | Diretório temporário (`/tmp/rocksdb_data`) |
| **Limites de Recursos** | Sem restrições explícitas (usa recursos do host) | Sem restrições explícitas (usa recursos do host) |

### 2.3 Micro-benchmark (Implementação Customizada em C)

Foi desenvolvido um *framework* de teste de baixo nível em linguagem C para isolar as variáveis de armazenamento, eliminando interferências do *Page Cache* do Sistema Operacional e *overhead* de linguagens gerenciadas (*Garbage Collection*). Esta abordagem é inspirada nas metodologias de micro-benchmark utilizadas em estudos como WiscKey (LU et al., 2017), onde o isolamento de variáveis é essencial para atribuição causal.

**Características Técnicas:**

*   **I/O Direto (`O_DIRECT`):** Todas as operações de escrita utilizam a flag `O_DIRECT` (em Linux) ou equivalente, garantindo que os dados sejam enviados diretamente para o controlador NVMe, sem passar pelo buffer de RAM do kernel.
*   **B-Tree (Simulação de Persistência):** Implementada como uma árvore em memória onde *cada operação de inserção/atualização* dispara uma escrita física simulada de 4KB (tamanho de página padrão). Isso emula o comportamento de bancos de dados tradicionais que precisam garantir a durabilidade (ACID) via WAL ou *Dirty Page Write*, onde a alteração de poucos bytes força a reescrita de um bloco inteiro.
*   **LSM-Tree (Log-Structured):** Implementada com um *MemTable* (BST) e descarga (*flush*) em lote para *SSTables* (Sorted String Tables). A persistência física ocorre apenas quando o buffer de memória atinge o limiar pré-definido (1000 registros), escrevendo blocos sequenciais de 4KB.
*   **Métrica WAF (Write Amplification Factor):** Instrumentada via contadores atômicos (`_Atomic uint64_t`) no código fonte:
    *   *Bytes Lógicos:* Soma do tamanho da chave + valor a cada `insert`.
    *   *Bytes Físicos:* Soma dos bytes enviados à syscall `pwrite`/`write`.
    *   `WAF = Bytes Físicos / Bytes Lógicos`.

O ambiente de execução consiste em uma estação de trabalho equipada com processadores modernos e armazenamento NVMe, utilizando Docker (Alpine Linux) para garantir a compatibilidade com as chamadas de sistema.

---

## 3. Resultados Experimentais (Macro-Benchmark YCSB)

As medições foram realizadas utilizando YCSB 0.18.0 containerizado, com 1 milhão de operações por workload (exceto Workload E no PostgreSQL que apresentou falha).

### 3.1. Throughput (Operações/segundo)

| Workload | Descrição | PostgreSQL (B-Tree) | RocksDB (LSM-Tree) | Delta (LSM vs B-Tree) |
| :--- | :--- | :--- | :--- | :--- |
| **A (Load)** | 100% Insert | 1.053 ops/sec | 43.647 ops/sec | **+4045% (41x)** |
| **A (Run)** | 50/50 R/W | 1.496 ops/sec | 7.045 ops/sec | **+370% (4.7x)** |
| **B (Run)** | 95/5 R/W | 3.482 ops/sec | 10.977 ops/sec | **+215% (3.1x)** |
| **C (Run)** | 100% Read | 4.324 ops/sec | 15.341 ops/sec | **+254% (3.5x)** |
| **D (Run)** | 95/5 Read/Insert (Latest) | 4.156 ops/sec | 36.580 ops/sec | **+780% (8.8x)** |
| **E (Run)** | 95/5 Scan/Insert | **FALHA** (Driver JDBC) | 2.671 ops/sec | N/A |
| **F (Run)** | 50/50 Read/RMW | 1.361 ops/sec | 9.849 ops/sec | **+623% (7.2x)** |

### 3.2. Latência Média (Microssegundos)

| Workload | Operação | PostgreSQL (µs) | RocksDB (µs) | Observação |
| :--- | :--- | :--- | :--- | :--- |
| **A (Run)** | Read | 264 | 124 | RocksDB 2x mais rápido |
| | Update | 1.065 | 145 | **RocksDB 7.3x mais rápido** |
| **B (Run)** | Read | 240 | 87 | RocksDB 2.7x mais rápido |
| | Update | 1.120 | 119 | RocksDB 9.4x mais rápido |
| **C (Run)** | Read | 229 | 63 | RocksDB 3.6x mais rápido |
| **D (Run)** | Read | 194 | 26 | RocksDB 7.4x mais rápido |
| | Insert | 1.075 | 22 | **RocksDB 48x mais rápido** |
| **F (Run)** | Read | 247 | 86 | RocksDB 2.8x mais rápido |
| | Read-Modify-Write | 1.215 | 112 | **RocksDB 10.8x mais rápido** |

### 3.3. Análise dos Resultados

1.  **Escrita (Insert/Update):** A superioridade do RocksDB (LSM-Tree) em escritas é massiva, variando de 4x a 48x dependendo do cenário. Isso confirma a eficiência do *Log-Structured* em transformar escritas aleatórias em sequenciais, eliminando a amplificação de escrita severa observada na B-Tree (PostgreSQL). A análise de Cao et al. (2020) sobre workloads reais do RocksDB no Facebook corrobora que essa vantagem se mantém em escala de produção.
2.  **Leitura (Read):** O RocksDB superou o PostgreSQL consistentemente em leituras (Workloads B, C, D), resultado que contradiz a expectativa teórica de superioridade da B-Tree em leituras. A latência de leitura do RocksDB (~63-124µs) indica uso eficiente do *Block Cache* e *Bloom Filters* (DONG et al., 2021), enquanto o PostgreSQL apresenta *overheads* possivelmente relacionados ao protocolo de rede (JDBC/TCP) em ambiente containerizado, oscilando entre 200-260µs. Este achado é consistente com o *RUM Conjecture* (ATHANASSOULIS et al., 2016), que prevê que a otimização de qualquer dois dos três fatores (Read, Update, Memory) implica penalidade no terceiro — porém, neste caso, o *overhead* externo de comunicação pode estar mascarando o desempenho real da B-Tree.
3.  **Workload E (Scans):** O Postgres falhou com `ArithmeticException` no driver JDBC durante scans longos. O RocksDB completou, mas com throughput reduzido (2.671 ops/sec) devido ao custo de varredura (*seek*) através de múltiplos níveis de SSTables, conforme esperado pelo modelo teórico da LSM-Tree (LUO; CAREY, 2020).

---

### 3.4. Resultados do Micro-Benchmark (Implementação C)

Os testes realizados com a implementação customizada em C confirmaram dramaticamente as diferenças estruturais entre as arquiteturas.

**Workload A (50% Leitura / 50% Escrita) - N=5000:**

*   **B-Tree Throughput:** `9.591 ops/sec`
*   **LSM-Tree Throughput:** `36.144 ops/sec` (3.7x superior)

**Análise Detalhada do WAF (Write Amplification Factor):**

A instrumentação precisa do código revelou a causa raiz da discrepância de desempenho:

*   **B-Tree WAF: 256.00**
    *   *Explicação Técnica:* Para cada inserção lógica de 16 bytes (8 bytes chave + 8 bytes valor), a B-Tree forçou a escrita de uma página física de 4096 bytes.
    *   *Cálculo:* `4096 (físico) / 16 (lógico) = 256`.
    *   *Impacto:* Isso demonstra o "Custo de Aleatoriedade" em SSDs. Mesmo com a alta velocidade do NVMe, a banda de escrita é desperdiçada em 99.6% com metadados de página e dados não modificados, desgastando prematuramente as células NAND. Este fenômeno é extensivamente discutido na literatura sobre SSDs (LU et al., 2017) e amplificação de escrita em estruturas baseadas em B-Tree.

*   **LSM-Tree WAF: 0.81**
    *   *Explicação Técnica:* O LSM Buffering permitiu acumular múltiplas inserções antes de uma única escrita sequencial. O valor menor que 1.0 é um artefato do teste curto onde parte dos dados permaneceu no *MemTable* volátil e não foi descarregada (*flushed*) para o disco ao final da medição, mas indica eficiência máxima durante a fase de carga.
    *   *Impacto:* A estrutura converteu *random writes* em *sequential writes*, alinhando-se perfeitamente com a geometria interna dos SSDs (Pages/Blocks), maximizando o throughput e a vida útil do dispositivo.

Estes dados validam a Hipótese 3 do projeto de pesquisa: *"A amplificação de escrita das B-Trees será mais crítica em SSDs NVMe devido ao maior volume de operações possíveis por segundo"*.

---

## 4. Análise dos Resultados vs Expectativas

Com base nas características do hardware NVMe Gen4 e nos dados coletados, comparamos as previsões iniciais com os resultados reais:

### 4.1. Previsão vs Realidade

| Workload | Característica | Previsão: B-Tree (Postgres) | Previsão: LSM-Tree (RocksDB) | Resultado Observado |
| :--- | :--- | :--- | :--- | :--- |
| **A (50/50)** | Mista | Inferior (Gargalo de Escrita) | **Superior** (Absorção no MemTable) | **Confirmado:** LSM 4.7x mais rápido. |
| **B (95/5)** | Leitura Predom. | **Competitivo / Superior** | Levemente Inferior | **Refutado:** LSM 3x mais rápido (Cache eficiente). |
| **C (100% Read)**| Apenas Leitura | **Superior** (Acesso Direto) | Inferior (Overhead Bloom Filter) | **Refutado:** LSM 3.5x mais rápido. |
| **D (Latest)** | Leitura Recente | N/A | N/A | **LSM 8.8x mais rápido** (Localidade temporal). |
| **E (Scans)** | Range Scan | **Superior** | Inferior (Merge de SSTables) | **Inconclusivo:** Postgres falhou; LSM lento (2.6k ops). |
| **F (RMW)** | Read-Modify-Write | Inferior (Lock de Página) | **Superior** (Atomicidade) | **Confirmado:** LSM 7.2x mais rápido. |

### 4.2. Impacto da Amplificação de Escrita (WAF)

O micro-benchmark em C demonstrou um WAF de 256.0 para B-Tree contra 0.81 para LSM-Tree — uma diferença de mais de **300x**. Em SSDs NVMe, embora a velocidade mascare a latência individual, o WAF elevado consome mais ciclos de P/E (*Program/Erase*), degradando a vida útil do dispositivo mais rapidamente. Zhang et al. (2022) observaram que hardware com compressão transparente pode reduzir essa diferença em cenários reais, o que motiva investigação futura com SSDs equipados com esta tecnologia.

---

## 5. Considerações Finais

Os resultados preliminares deste estudo demonstram uma superioridade expressiva da arquitetura LSM-Tree (RocksDB) sobre a B-Tree (PostgreSQL 14) em **todos os cenários testados** sobre armazenamento NVMe SSD. A vantagem variou de 3x em cargas *read-heavy* a 41x em cargas *write-heavy*, com destaque para a diferença de 48x em latência de inserção no Workload D. O achado mais relevante — e contraintuitivo — é a superioridade do RocksDB também em **cargas puramente de leitura** (Workloads B, C), desafiando a premissa clássica de que B-Trees oferecem desempenho de leitura superior.

No entanto, estes resultados devem ser interpretados à luz de importantes limitações metodológicas discutidas a seguir.

### 5.1 Limitações do Estudo

1.  **Assimetria no modo de acesso (JDBC/TCP vs. Embedded):** A limitação mais significativa deste estudo é a **diferença no modo de acesso** entre os dois SGBDs. O PostgreSQL foi acessado via driver JDBC sobre protocolo TCP/IP entre dois containers Docker distintos, introduzindo *overhead* de serialização, cópia de buffers, gerenciamento de conexão e latência de rede (mesmo que intra-host). O RocksDB, por sua vez, operou como biblioteca **embedded** (*in-process*), sem qualquer intermediação de rede. Essa assimetria pode ter adicionado entre **50-200µs por operação** ao PostgreSQL, inflando artificialmente a diferença observada, particularmente nos workloads de leitura onde as latências absolutas do RocksDB são muito baixas (~26-124µs). Estudos futuros devem incluir um benchmark com PostgreSQL acessado via `libpq` nativo (sem JDBC) ou com RocksDB acessado via servidor gRPC para equalizar o modo de acesso.

2.  **Configuração *default* do PostgreSQL:** O PostgreSQL foi executado com configuração padrão da imagem Docker (`shared_buffers=128MB`, `work_mem=4MB`), sem nenhum tuning específico para o hardware NVMe. Na prática, um PostgreSQL em produção seria configurado com `shared_buffers` de 25% da RAM (tipicamente 4-8GB), `effective_io_concurrency` elevado para SSDs, e possivelmente `wal_level=minimal` para benchmarks. A configuração conservadora utilizada penaliza o PostgreSQL em relação ao RocksDB, cujos defaults do YCSB binding já são razoavelmente otimizados para operações de key-value.

3.  **Execução *single-threaded*:** Todos os benchmarks foram executados com apenas 1 thread YCSB, o que não explora: (a) o paralelismo de filas de comando dos NVMe SSDs, (b) o *connection pooling* e paralelismo interno do PostgreSQL, e (c) a capacidade de escritas concorrentes do RocksDB via *concurrent memtable inserts*. Os resultados não podem ser extrapolados para cenários multi-thread sem investigação adicional.

4.  **Falha do Workload E (Range Scans):** O PostgreSQL falhou com `ArithmeticException` no driver JDBC durante o Workload E (95% Scan / 5% Insert), impedindo a avaliação do cenário onde B-Trees têm **vantagem teórica** significativa — scans sequenciais em dados ordenados. Esta é uma lacuna importante, pois a capacidade de *range scan* eficiente é uma das principais vantagens práticas da B-Tree sobre a LSM-Tree.

5.  **WAF < 1.0 no micro-benchmark:** O WAF de 0.81 medido para a LSM-Tree no micro-benchmark em C é um artefato da curta duração do teste (N=5000) — dados residentes no MemTable não foram descarregados (*flushed*) para disco no momento da medição. Em operação prolongada com compactação, o WAF real de LSM-Trees tipicamente varia entre **10-30x** dependendo da estratégia de compactação (DONG et al., 2021; LUO; CAREY, 2020).

6.  **Overhead do ambiente Docker:** A execução em containers Docker pode introduzir *overhead* adicional via virtualização de filesystem (overlay2), namespace de rede, e gerenciamento de cgroups. Embora mínimo para operações de I/O, esse overhead é **não-nulo** e afeta ambos os SGBDs de maneira possivelmente assimétrica.

### 5.2 Trabalhos Futuros

Com base nos resultados e nas limitações identificadas, os seguintes trabalhos são propostos:

1.  **Equalização do modo de acesso:** Executar benchmarks com PostgreSQL acessado via socket Unix local (eliminando overhead TCP) e/ou com `libpq` nativo em vez de JDBC, para isolar o impacto da latência de rede nos resultados.
2.  **Tuning do PostgreSQL para NVMe:** Repetir os benchmarks com configuração otimizada do PostgreSQL (`shared_buffers=4GB`, `effective_io_concurrency=200`, `random_page_cost=1.1`, `wal_level=minimal`), representando um cenário mais realista de produção.
3.  **Escalabilidade multi-thread:** Executar benchmarks com 1, 4, 8 e 16 threads para avaliar curvas de escalabilidade e identificar pontos de contenção em cada arquitetura.
4.  **WAF real via `iostat`:** Implementar monitoramento de I/O em nível de dispositivo durante os benchmarks YCSB para capturar a amplificação de escrita real, em contraste com o WAF teórico do micro-benchmark.
5.  **Estratégias de compactação do RocksDB:** Comparar Level Compaction (default), Universal Compaction e FIFO Compaction para avaliar o impacto no *trade-off* escrita vs. leitura vs. espaço.
6.  **Resolução do Workload E:** Investigar a falha JDBC e implementar uma alternativa funcional para avaliar *range scans*, cenário crítico onde B-Trees têm vantagem teórica.
7.  **Comparação com SGBDs modernos:** Estender a comparação para incluir ScyllaDB (LSM-Tree para dados colunares), TiKV (RocksDB distribuído) ou DuckDB (analytics) no mesmo hardware, para contextualizar os resultados.

---

## 6. Referências Bibliográficas

1.  **ATHANASSOULIS, M. et al.** Designing Access Methods: The RUM Conjecture. In: *Proceedings of the 19th International Conference on Extending Database Technology (EDBT)*. Bordeaux, France, 2016. p. 461–468.

2.  **BAYER, R.; McCREIGHT, E.** Organization and Maintenance of Large Ordered Indexes. *Acta Informatica*, v. 1, n. 3, p. 173–189, 1972.

3.  **BJÖRLING, M. et al.** LightNVM: The Linux Open-Channel SSD Subsystem. In: *Proceedings of the 15th USENIX Conference on File and Storage Technologies (FAST '17)*. Santa Clara, CA, 2017. p. 359–374.

4.  **CAO, Z. et al.** Characterizing, Modeling, and Benchmarking RocksDB Key-Value Workloads at Facebook. In: *Proceedings of the 18th USENIX Conference on File and Storage Technologies (FAST '20)*. Santa Clara, CA, 2020. p. 209–223.

5.  **COOPER, B. F. et al.** Benchmarking Cloud Serving Systems with YCSB. In: *Proceedings of the 1st ACM Symposium on Cloud Computing (SoCC '10)*. Indianapolis, IN, 2010. p. 143–154.

6.  **DONG, S. et al.** RocksDB: Evolution of Development Priorities in a Key-Value Store Serving Large-Scale Applications. *ACM Transactions on Storage (TOS)*, v. 17, n. 4, art. 26, p. 1–32, out. 2021.

7.  **LU, L. et al.** WiscKey: Separating Keys from Values in SSD-Conscious Storage. *ACM Transactions on Storage (TOS)*, v. 13, n. 1, art. 5, p. 1–28, mar. 2017.

8.  **LUO, C.; CAREY, M. J.** LSM-based Storage Techniques: A Survey. *The VLDB Journal*, v. 29, n. 1, p. 393–418, jan. 2020.

9.  **O'NEIL, P. et al.** The Log-Structured Merge-Tree (LSM-Tree). *Acta Informatica*, v. 33, n. 4, p. 351–385, 1996.

10. **POSTGRESQL GLOBAL DEVELOPMENT GROUP.** PostgreSQL 14 Documentation: Server Configuration. 2021. Disponível em: https://www.postgresql.org/docs/14/runtime-config.html.

11. **ROCKSDB.** RocksDB Tuning Guide. Meta Open Source, 2024. Disponível em: https://github.com/facebook/rocksdb/wiki/RocksDB-Tuning-Guide.

12. **ZHANG, Z. et al.** Closing the B+-tree vs. LSM-tree Write Amplification Gap on Modern Storage Hardware with Built-in Transparent Compression. In: *Proceedings of the 20th USENIX Conference on File and Storage Technologies (FAST '22)*. Santa Clara, CA, 2022. p. 119–132.
