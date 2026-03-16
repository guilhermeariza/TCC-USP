# Projeto TCC: B-Trees vs LSM-Trees em NVMe SSDs

## Visão Geral

TCC (pós-graduação) comparando desempenho de **B-Trees** (PostgreSQL 14) e **LSM-Trees** (RocksDB) em SSDs NVMe Gen4 (Kingston NV2 1TB PCIe 4.0). Usa YCSB como framework de macro-benchmark e uma implementação customizada em C como micro-benchmark.

**Hipótese:** LSM-Trees oferecem vantagem em escrita (I/O sequencial), enquanto B-Trees se beneficiam do acesso aleatório rápido dos NVMe em leitura.

**Resultado preliminar:** RocksDB superou PostgreSQL em **todos** os cenários testados — de 3x (read-heavy) a 41x (write-heavy). WAF medido: B-Tree 256.0 vs LSM-Tree 0.81.

## Estrutura do Repositório

- `benchmarks/` — Macro-benchmarks YCSB via Docker (PostgreSQL + RocksDB, 6 workloads). Ver [README](benchmarks/README.md)
- `structures-comparison-c/` — Micro-benchmark em C com O_DIRECT, multithreading e instrumentação WAF. Ver [README](structures-comparison-c/README.md)
- `docs/` — Documentação acadêmica e relatórios
  - `resultados-preliminares.md` — [Análise completa com dados de benchmark](docs/resultados-preliminares.md)
  - `projeto-de-pesquisa.pdf` — Documento original do projeto
  - `archive/` — Versões anteriores de documentos
  - `logs/` — Logs históricos de execução de benchmarks
  - `templates/` — Templates acadêmicos (TCC, resultados preliminares)
- `scripts/` — Scripts utilitários (extração de texto de PDF)

## Como Executar

- **Benchmarks YCSB:** `cd benchmarks && docker-compose up --build` (4h+, 10M registros)
- **Micro-benchmark C:** `cd structures-comparison-c && docker build -t bench-c . && docker run --rm bench-c`

## Parâmetros dos Benchmarks

- **YCSB:** 10M registros, 1M ops/workload, single-threaded, distribuição Zipfian
- **Micro-benchmark C:** O_DIRECT, 8 threads, páginas de 4KB, Workload A (50/50 R/W)
- **Métricas:** Throughput (ops/sec), Latência (avg, p95, p99), WAF (Write Amplification Factor)

## Convenções

- C: padrão C99, variáveis em inglês, comentários em português
- Docs acadêmicos: normas ABNT, linguagem formal, português
- Gráficos: Matplotlib, estilo acadêmico (fundo branco, cores distinguíveis em P&B)
