# Projeto TCC: B-Trees vs LSM-Trees em SSDs NVMe

## Objetivo
Analisar comparativamente o desempenho de **B-Trees** (PostgreSQL 14) e **LSM-Trees** (RocksDB) em armazenamento NVMe SSD, utilizando o YCSB 0.17.0 como framework de benchmark.

## Hipótese
As características de I/O sequencial das LSM-Trees oferecem vantagem em cargas de escrita intensiva, enquanto B-Trees se beneficiam de acesso aleatório rápido dos NVMe SSDs em cargas de leitura.

## Estrutura do Projeto
- `benchmarks/` — YCSB benchmarks automatizados via Docker Compose
  - `configs/` — Definições dos 6 workloads (A-F)
  - `scripts/` — Automação (Python/Bash)
  - `results/` — Logs de saída dos benchmarks
  - `analysis/` — Scripts de análise e gráficos
- `structures-comparison-c/` — Micro-benchmark em C puro (B-Tree vs LSM-Tree)
- `structures-comparison/` — Implementação comparativa em Rust
- `ProjetoDePesquisa.pdf` — Documento original do projeto de pesquisa
- `Resultados_Preliminares_Robust.md` — Documento de resultados preliminares

## Como Executar
- **Benchmarks YCSB**: `cd benchmarks && docker-compose up --build` (4h+)
- **Micro-benchmark C**: `cd structures-comparison-c && make && ./benchmark`

## Métricas de Interesse
- Throughput (ops/sec)
- Latência média e percentis (p95, p99)
- Write Amplification Factor (WAF)

## Convenções
- Código C: padrão C99, variáveis em inglês, comentários em português
- Documentos acadêmicos: normas ABNT, linguagem formal
- Gráficos: Matplotlib, estilo acadêmico (fundo branco, cores distinguíveis em P&B)
