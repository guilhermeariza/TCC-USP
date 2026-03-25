> [Voltar ao projeto](../README.md) · [Contexto IA](../CLAUDE.md)

# Adequações ao Feedback do Orientador

**Data:** 24 de Março de 2026
**Referência:** Feedback recebido na avaliação dos resultados preliminares

---

## 1. Objetivo Geral e Objetivos Específicos

### Objetivo Geral

Avaliar comparativamente o desempenho de estruturas de dados **B-Tree** e **LSM-Tree** em dispositivos de armazenamento **SSD NVMe PCIe 4.0**, investigando como as características de alta vazão e baixa latência desse hardware impactam o *trade-off* clássico entre eficiência de leitura e eficiência de escrita.

### Objetivos Específicos

1. **Medir throughput e latência** de operações CRUD em cenários padronizados (YCSB Workloads A-F) usando PostgreSQL 14 (B-Tree) e RocksDB (LSM-Tree) como representantes das respectivas arquiteturas.
2. **Quantificar o Write Amplification Factor (WAF)** de ambas as estruturas, isolando a amplificação de escrita como métrica explicativa do desempenho observado.
3. **Implementar um micro-benchmark em linguagem C** com I/O direto (`O_DIRECT`) para isolar o comportamento de I/O das estruturas de dados, eliminando interferências do *page cache* do sistema operacional e de camadas de abstração de SGBDs.
4. **Analisar o impacto do NVMe** nos *trade-offs* tradicionais, avaliando se a alta velocidade de acesso aleatório dos SSDs NVMe favorece as B-Trees (otimizadas para leitura) em relação às LSM-Trees (otimizadas para escrita).

---

## 2. Configuração Detalhada dos SGBDs

### 2.1 PostgreSQL 14

**Ambiente:** Container Docker (`postgres:14-alpine`), acesso via JDBC/TCP pelo YCSB.

| Parâmetro | Valor | Justificativa |
|-----------|-------|---------------|
| `shared_buffers` | 128 MB (default) | Configuração padrão para reprodutibilidade |
| `work_mem` | 4 MB (default) | Não alterado; operações YCSB são pontuais |
| `effective_cache_size` | 4 GB (default) | Estimativa do planner para cache do SO |
| `wal_level` | `replica` (default) | Nível mínimo de WAL |
| `max_wal_size` | 1 GB (default) | Checkpoints automáticos |
| `fsync` | `on` (default) | Garantia de durabilidade (ACID) |
| `synchronous_commit` | `on` (default) | Commits síncronos para durabilidade total |
| `checkpoint_completion_target` | 0.9 (default) | Espalhamento de checkpoint I/O |

**Acesso YCSB:** Binding JDBC com driver PostgreSQL, conexão via TCP (`jdbc:postgresql://postgres:5432/ycsb`).

**Observação sobre tuning:** Optou-se por manter as configurações *default* do PostgreSQL para garantir reprodutibilidade e representar o cenário *out-of-the-box*. Em produção, parâmetros como `shared_buffers` (recomendado 25% da RAM) e `effective_cache_size` (recomendado 50-75% da RAM) seriam ajustados, o que potencialmente melhoraria o desempenho do PostgreSQL. Esta é uma limitação explícita do estudo.

### 2.2 RocksDB

**Ambiente:** Binding Java nativo do YCSB, acesso embedded (sem overhead de rede).

| Parâmetro | Valor | Justificativa |
|-----------|-------|---------------|
| Compaction style | Level (default) | Estratégia padrão, melhor read amplification |
| Write buffer size | 64 MB (default) | MemTable padrão |
| Block cache | 8 MB (default) | Cache de blocos para leituras |
| WAL | Habilitado (default) | Write-Ahead Log para durabilidade |
| Compression | Snappy (default) | Compressão leve, padrão YCSB |
| Max write buffer number | 2 (default) | Número de MemTables antes de stall |
| Level0 file num compaction trigger | 4 (default) | Trigger de compaction |

**Acesso YCSB:** Binding RocksDB nativo (JNI), acesso direto ao sistema de arquivos sem overhead de rede.

### 2.3 Assimetria de Acesso

Uma assimetria relevante na configuração é que o PostgreSQL é acessado via **JDBC/TCP** (overhead de serialização, rede loopback, e protocolo PostgreSQL wire), enquanto o RocksDB é acessado via **JNI embedded** (chamadas diretas à biblioteca C++). Esta diferença introduz um overhead sistemático a favor do RocksDB que é discutido nas limitações (Seção 4).

---

## 3. Referencial Bibliográfico Expandido

### Obras Seminais e Surveys

1. **O'Neil, P. et al.** (1996). "The Log-Structured Merge-Tree (LSM-Tree)." *Acta Informatica*, 33(4), pp. 351-385.
   - Artigo original que introduz a LSM-Tree. Define o conceito de *rolling merge* e analisa o trade-off entre *insert cost* e *find cost*.

2. **Bayer, R.; McCreight, E.** (1972). "Organization and Maintenance of Large Ordered Indexes." *Acta Informatica*, 1(3), pp. 173-189.
   - Artigo fundacional da B-Tree. Estabelece a estrutura balanceada que garante O(log n) para operações de busca.

3. **Luo, C.; Carey, M.J.** (2020). "LSM-based Storage Techniques: A Survey." *The VLDB Journal*, 29(1), pp. 393-418.
   - Survey abrangente das técnicas LSM modernas, incluindo estratégias de compaction (leveled, tiered, FIFO), bloom filters, e otimizações para SSDs.

### RocksDB e Implementações LSM Modernas

4. **Dong, S. et al.** (2021). "RocksDB: Evolution of Development Priorities in a Key-value Store Serving Large-scale Applications." *ACM Transactions on Storage*, 17(4), Article 26.
   - Análise da evolução do RocksDB no Facebook/Meta. Discute trade-offs de space amplification, write amplification, e read amplification.

5. **Lu, L. et al.** (2017). "WiscKey: Separating Keys from Values in SSD-Conscious Storage." *ACM Transactions on Storage*, 13(1), Article 5.
   - Proposta de separação chave-valor para reduzir write amplification em SSDs. Demonstra ganhos de 2.5-100x sobre LevelDB.

### Write Amplification e SSDs

6. **Hu, X. et al.** (2009). "Write Amplification Analysis in Flash-Based Solid State Drives." *SYSTOR '09*.
   - Análise formal do WAF em SSDs, incluindo o impacto do garbage collection do FTL (Flash Translation Layer).

7. **Hao, M. et al.** (2016). "The Unwritten Contract of Solid State Drives." *EuroSys '16*.
   - Demonstra que SSDs NVMe têm comportamentos não-documentados que afetam desempenho de bancos de dados, incluindo variação de latência sob write pressure.

### NVMe e Hardware Moderno

8. **Bjørling, M. et al.** (2017). "LightNVM: The Linux Open-Channel SSD Subsystem." *FAST '17*.
   - Discute como SSDs NVMe com acesso direto eliminam a camada FTL, permitindo otimizações de I/O específicas para bancos de dados.

9. **Klimovic, A. et al.** (2018). "Understanding Ephemeral Storage for Serverless Analytics." *NSDI '18*.
   - Análise de desempenho de armazenamento NVMe em cenários de alta concorrência, relevante para entender o paralelismo de filas do NVMe.

### Comparações de SGBDs em Hardware Moderno

10. **Cao, Z. et al.** (2020). "Characterizing, Modeling, and Benchmarking RocksDB Key-Value Workloads at Facebook." *FAST '20*.
    - Caracterização de workloads reais do RocksDB em produção. Demonstra que WAF em produção varia de 3x a 40x dependendo do padrão de compaction.

11. **Cooper, B.F. et al.** (2010). "Benchmarking Cloud Serving Systems with YCSB." *SoCC '10*.
    - Artigo original do YCSB. Define os workloads A-F e a metodologia de benchmark utilizada neste TCC.

12. **Athanassoulis, M. et al.** (2016). "Designing Access Methods: The RUM Conjecture." *EDBT '16*.
    - Formaliza o RUM Conjecture: Read, Update, Memory — qualquer estrutura de dados pode otimizar no máximo dois dos três. Framework teórico para analisar B-Trees vs LSM-Trees.

---

## 4. Limitações e Trabalhos Futuros

### 4.1 Limitações

#### Overhead do Ambiente Containerizado
O PostgreSQL foi executado em container Docker e acessado via JDBC/TCP, enquanto o RocksDB foi acessado via JNI embedded. Esta assimetria introduz overhead adicional ao PostgreSQL:
- **Serialização JDBC:** Conversão de dados para formato wire protocol do PostgreSQL.
- **Rede TCP loopback:** Latência adicional de ~50-100μs por operação (loopback Docker networking).
- **Parse e plan:** Cada query YCSB passa pelo parser e planner do PostgreSQL, enquanto RocksDB recebe chamadas diretas de get/put.

Em testes com PostgreSQL nativo (sem Docker, acesso via Unix domain socket), espera-se redução de 20-40% na latência. Esta limitação é inerente ao design do YCSB, que trata SGBDs relacionais como serviços de rede.

#### Configurações Default
Ambos os SGBDs foram testados com configurações padrão (*out-of-the-box*). Para PostgreSQL, o tuning de `shared_buffers`, `effective_cache_size`, `random_page_cost` e desabilitação de `synchronous_commit` poderia melhorar significativamente o throughput. Para RocksDB, ajustes no tamanho do write buffer e na estratégia de compaction poderiam alterar o perfil de WAF.

#### Execução Single-Threaded (YCSB)
Os macro-benchmarks YCSB foram executados com um único thread cliente. SSDs NVMe se beneficiam de I/O paralelo via múltiplas filas (NVMe queues), e testes multi-threaded poderiam revelar vantagens adicionais para estruturas que suportam alta concorrência.

#### Simplificações do Micro-benchmark
O micro-benchmark em C implementa versões simplificadas das estruturas:
- **B-Tree:** Buffer pool com 64 slots sem WAL (*Write-Ahead Log*). SGBDs reais combinam buffer pool + WAL + checkpoint, o que altera o perfil de WAF.
- **LSM-Tree:** Sem compaction (*merge* de SSTables). Em sistemas reais como RocksDB, a compaction é o principal contribuinte para write amplification (WAF de 10-40x em produção).
- **Sem bloom filters:** A implementação LSM busca linearmente em SSTables, enquanto implementações reais usam bloom filters para eliminar >99% das buscas negativas.

### 4.2 Trabalhos Futuros

1. **PostgreSQL nativo:** Repetir os macro-benchmarks com PostgreSQL instalado nativamente (sem Docker) e acessado via Unix domain socket, eliminando o overhead JDBC/TCP.
2. **Tuning otimizado:** Configurar ambos os SGBDs com parâmetros de produção (`shared_buffers = 25% RAM`, `effective_cache_size = 75% RAM`, desabilitar `synchronous_commit` para parity com RocksDB).
3. **Multi-threading YCSB:** Executar com 4, 8, 16, e 32 threads cliente para avaliar o impacto do paralelismo NVMe no desempenho de cada estrutura.
4. **Gerações de NVMe:** Comparar resultados em SSDs NVMe Gen3 vs Gen4 vs Gen5 para isolar o impacto da velocidade do hardware nos trade-offs das estruturas.
5. **Compaction e bloom filters no micro-benchmark:** Adicionar compaction ao LSM para medir WAF realista e bloom filters para avaliar o impacto em latência de leitura.
6. **Métricas de desgaste:** Monitorar SMART attributes do SSD durante os benchmarks para correlacionar WAF com desgaste real do dispositivo (P/E cycles, Percentage Used).

---

## 5. Palavras-Chave

**Português:** B-Tree, LSM-Tree, NVMe, SSD, Amplificação de Escrita, Benchmark, PostgreSQL, RocksDB, YCSB, Estruturas de Dados, Armazenamento

**English:** B-Tree, LSM-Tree, NVMe, SSD, Write Amplification, Benchmark, PostgreSQL, RocksDB, YCSB, Data Structures, Storage
