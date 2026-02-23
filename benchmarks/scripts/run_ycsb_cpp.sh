#!/bin/bash
# ==============================================================================
# run_ycsb_cpp.sh
# Executa benchmarks YCSB-cpp para RocksDB (LSM-Tree) e LMDB (B+Tree)
# ==============================================================================
set -e

# --- Configuração ---
YCSB_BIN="/usr/local/bin/ycsb"
CONFIGS_DIR="/app/configs"
BASE_RUNS_DIR="/app/runs"

# Modo de teste rápido (para validação)
QUICK_TEST=false
if [ "$1" = "--quick-test" ]; then
    QUICK_TEST=true
    echo "=== MODO TESTE RÁPIDO ATIVADO ==="
fi

# --- Calcular ID da execução ---
mkdir -p "$BASE_RUNS_DIR"
LAST_RUN=$(ls -d "$BASE_RUNS_DIR"/cpp_run_* 2>/dev/null | sort | tail -n 1)
if [ -z "$LAST_RUN" ]; then
    NEXT_NUM=1
else
    LAST_NUM=$(basename "$LAST_RUN" | sed 's/cpp_run_//' | cut -d'_' -f1 | sed 's/^0*//')
    NEXT_NUM=$((LAST_NUM + 1))
fi

RUN_ID=$(printf "cpp_run_%03d_%s" $NEXT_NUM "$(date +%Y%m%d_%H%M%S)")
RUN_DIR="$BASE_RUNS_DIR/$RUN_ID"
mkdir -p "$RUN_DIR"

echo "================================================================"
echo "YCSB-cpp Benchmark Run: $RUN_ID"
echo "Databases: RocksDB (LSM-Tree) vs LMDB (B+Tree)"
echo "Results: $RUN_DIR"
echo "================================================================"

# --- Parâmetros de override para teste rápido ---
EXTRA_PARAMS=""
if [ "$QUICK_TEST" = true ]; then
    EXTRA_PARAMS="-p recordcount=1000 -p operationcount=500"
    echo "Quick test: recordcount=1000, operationcount=500"
fi

# --- Função para executar um benchmark ---
run_benchmark() {
    local DB_NAME=$1
    local DB_LABEL=$2
    local PROPS_FILE=$3
    local DB_PATH=$4

    echo ""
    echo "========================================"
    echo "Starting benchmarks for: $DB_LABEL"
    echo "========================================"

    local OUTPUT_DIR="$RUN_DIR/results/$DB_NAME"
    mkdir -p "$OUTPUT_DIR"

    # Limpar diretório do banco
    rm -rf "$DB_PATH"
    mkdir -p "$DB_PATH"

    # Lista de workloads (A primeiro faz o LOAD, demais reutilizam)
    local WORKLOADS=("workloada" "workloadb" "workloadc" "workloadd" "workloade" "workloadf")

    for workload in "${WORKLOADS[@]}"; do
        local WORKLOAD_FILE="$CONFIGS_DIR/$workload"

        if [ ! -f "$WORKLOAD_FILE" ]; then
            echo "WARN: Workload file not found: $WORKLOAD_FILE, skipping..."
            continue
        fi

        echo ""
        echo "--- $DB_LABEL / $workload ---"

        # Limpar banco antes de cada workload (load + run fresco)
        rm -rf "$DB_PATH"/*

        # LOAD phase
        echo "  [LOAD] Loading data..."
        local LOAD_LOG="$OUTPUT_DIR/${DB_NAME}_${workload}_load.log"
        
        local DB_PATH_KEY="rocksdb.dbname"
        if [ "$DB_NAME" == "lmdb" ]; then DB_PATH_KEY="lmdb.dbpath"; fi

        $YCSB_BIN -load -db "$DB_NAME" \
            -P "$WORKLOAD_FILE" \
            -P "$PROPS_FILE" \
            -p "$DB_PATH_KEY=$DB_PATH" \
            $EXTRA_PARAMS \
            -s \
            > "$LOAD_LOG" 2>&1 || {
                echo "  [LOAD] WARNING: Load phase had errors (see $LOAD_LOG)"
            }

        # RUN phase
        echo "  [RUN]  Running workload..."
        local RUN_LOG="$OUTPUT_DIR/${DB_NAME}_${workload}_run.log"
        $YCSB_BIN -run -db "$DB_NAME" \
            -P "$WORKLOAD_FILE" \
            -P "$PROPS_FILE" \
            -p "$DB_PATH_KEY=$DB_PATH" \
            $EXTRA_PARAMS \
            -s \
            > "$RUN_LOG" 2>&1 || {
                echo "  [RUN]  WARNING: Run phase had errors (see $RUN_LOG)"
            }

        echo "  Done. Results in: $RUN_LOG"
    done

    echo ""
    echo "$DB_LABEL benchmarks complete."
}

# --- Executar RocksDB ---
ROCKSDB_PATH="/tmp/rocksdb_ycsb_cpp"
ROCKSDB_PROPS="$CONFIGS_DIR/rocksdb.properties"

# Override do path no properties
run_benchmark "rocksdb" "RocksDB (LSM-Tree)" "$ROCKSDB_PROPS" "$ROCKSDB_PATH"

# --- Executar LMDB ---
LMDB_PATH="/tmp/lmdb_ycsb_cpp"
LMDB_PROPS="$CONFIGS_DIR/lmdb.properties"

run_benchmark "lmdb" "LMDB (B+Tree)" "$LMDB_PROPS" "$LMDB_PATH"

# --- Executar Análise ---
echo ""
echo "================================================================"
echo "Generating analysis..."
echo "================================================================"

if [ -f "/app/analysis/analyze_cpp_results.py" ]; then
    python3 /app/analysis/analyze_cpp_results.py "$RUN_DIR"
else
    echo "Analysis script not found, skipping..."
fi

echo ""
echo "================================================================"
echo "Benchmark run complete: $RUN_ID"
echo "Results saved to: $RUN_DIR"
echo "================================================================"
