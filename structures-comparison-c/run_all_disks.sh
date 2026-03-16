#!/bin/bash
# =============================================================
# Execucao do micro-benchmark nos 3 discos e analise automatica
# =============================================================
#
# Uso:
#   bash run_all_disks.sh              # Valores padrao (N=100000, 8 threads)
#   bash run_all_disks.sh -n 50000     # Personalizar N
#   bash run_all_disks.sh -t 4         # Personalizar threads
#
# Pre-requisitos:
#   - benchmark compilado (make)
#   - Python 3 com pandas, matplotlib, numpy
#   - Pastas c-comparison criadas em C:\, D:\, E:\

set -e

# Valores padrao
N_RECORDS=100000
N_THREADS=8
WARMUP=1000
BENCHMARK="./benchmark"

# Parsing de argumentos
while getopts "n:t:u:" opt; do
    case $opt in
        n) N_RECORDS=$OPTARG ;;
        t) N_THREADS=$OPTARG ;;
        u) WARMUP=$OPTARG ;;
        *) echo "Uso: $0 [-n records] [-t threads] [-u warmup]"; exit 1 ;;
    esac
done

# Discos para testar
DISKS=("C:/c-comparison" "D:/c-comparison" "E:/c-comparison")
DISK_NAMES=("NVMe" "SSD_SATA" "HDD")

echo "============================================================="
echo "  Micro-Benchmark: B-Tree vs B+Tree vs LSM-Tree"
echo "  Registros: $N_RECORDS | Threads: $N_THREADS | Warmup: $WARMUP"
echo "============================================================="

# Verificar se o benchmark existe
if [ ! -f "$BENCHMARK" ]; then
    echo "Erro: binario '$BENCHMARK' nao encontrado."
    echo "Execute 'make' primeiro para compilar."
    exit 1
fi

# Executar em cada disco
for i in "${!DISKS[@]}"; do
    DISK="${DISKS[$i]}"
    NAME="${DISK_NAMES[$i]}"
    CSV="$DISK/results.csv"

    echo ""
    echo "============================================================="
    echo "  Disco: $NAME ($DISK)"
    echo "============================================================="

    # Verificar se o diretorio existe
    if [ ! -d "$DISK" ]; then
        echo "Aviso: diretorio $DISK nao existe, pulando."
        continue
    fi

    # Executar benchmark
    $BENCHMARK -d "$DISK" -n $N_RECORDS -w all -o "$CSV" -t $N_THREADS -u $WARMUP

    echo "  Resultados salvos em: $CSV"
done

echo ""
echo "============================================================="
echo "  Gerando graficos e analise..."
echo "============================================================="

# Diretorio do script de analise
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ANALYSIS_DIR="$SCRIPT_DIR/analysis"

# Verificar Python
if ! command -v python3 &> /dev/null && ! command -v python &> /dev/null; then
    echo "Aviso: Python nao encontrado. Execute manualmente:"
    echo "  cd $ANALYSIS_DIR && python analyze_micro.py"
    exit 0
fi

PYTHON=$(command -v python3 || command -v python)

# Instalar dependencias se necessario
if [ -f "$ANALYSIS_DIR/requirements.txt" ]; then
    $PYTHON -m pip install -r "$ANALYSIS_DIR/requirements.txt" --quiet 2>/dev/null || true
fi

# Coletar CSVs existentes
CSV_ARGS=""
for DISK in "${DISKS[@]}"; do
    CSV="$DISK/results.csv"
    if [ -f "$CSV" ]; then
        CSV_ARGS="$CSV_ARGS $CSV"
    fi
done

if [ -z "$CSV_ARGS" ]; then
    echo "Erro: nenhum CSV encontrado."
    exit 1
fi

# Executar analise
$PYTHON "$ANALYSIS_DIR/analyze_micro.py" $CSV_ARGS

echo ""
echo "============================================================="
echo "  Concluido!"
echo "  Graficos em: $ANALYSIS_DIR/charts/"
echo "  Tabelas em:  $ANALYSIS_DIR/summary_tables.md"
echo "  Documento:   docs/resultados-micro-benchmarks.md"
echo "============================================================="
