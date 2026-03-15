# Projeto TCC: B-Trees vs LSM-Trees em NVMe SSDs

## Visão Geral

Análise comparativa de desempenho entre B-Trees (PostgreSQL 14) e LSM-Trees (RocksDB) em SSDs NVMe Gen4, utilizando YCSB como framework de benchmark.

**Hipótese:** LSM-Trees oferecem vantagem em escrita (I/O sequencial), enquanto B-Trees se beneficiam do acesso aleatório rápido dos NVMe em leitura.

## Estrutura do Repositório

- `benchmarks/` — Macro-benchmarks YCSB via Docker. Ver [benchmarks/README.md](benchmarks/README.md)
- `structures-comparison-c/` — Micro-benchmark em C (O_DIRECT). Ver [README](structures-comparison-c/README.md)
- `structures-comparison/` — Implementação comparativa em Rust. Ver [README](structures-comparison/README.md)
- `docs/` — Documentação acadêmica, templates e logs históricos
- `scripts/` — Scripts utilitários (extração de PDF)

## Como Executar

- **Benchmarks YCSB:** `cd benchmarks && docker-compose up --build` (4h+)
- **Micro-benchmark C:** `cd structures-comparison-c && make && ./benchmark`

## Métricas de Interesse

- Throughput (ops/sec)
- Latência (avg, p95, p99)
- WAF (Write Amplification Factor)

## Convenções

- C: padrão C99, variáveis em inglês, comentários em português
- Docs acadêmicos: ABNT, linguagem formal
- Gráficos: Matplotlib, estilo acadêmico (fundo branco, cores distinguíveis em P&B)

## Documentação Detalhada

- [Resultados Preliminares](docs/resultados-preliminares.md) — Análise completa com dados de benchmark
- [Troubleshooting Docker](benchmarks/TROUBLESHOOTING.md) — Problemas conhecidos com Docker/benchmarks
- [Projeto de Pesquisa](docs/projeto-de-pesquisa.pdf) — Documento original do projeto
