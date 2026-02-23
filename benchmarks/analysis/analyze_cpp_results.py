#!/usr/bin/env python3
# ==============================================================================
# analyze_cpp_results.py
# Análise comparativa: RocksDB (LSM-Tree) vs LMDB (B+Tree) via YCSB-cpp
# Gráficos em estilo acadêmico (ABNT-friendly)
# ==============================================================================

import os
import sys
import re
import pandas as pd
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import numpy as np

# --- Estilo acadêmico para gráficos ---
plt.rcParams.update({
    'figure.figsize': (10, 6),
    'figure.dpi': 150,
    'font.size': 12,
    'font.family': 'serif',
    'axes.grid': True,
    'grid.alpha': 0.3,
    'axes.facecolor': 'white',
    'figure.facecolor': 'white',
    'axes.edgecolor': 'black',
    'axes.linewidth': 1.2,
    'legend.frameon': True,
    'legend.edgecolor': 'black',
})

# Cores distinguíveis em P&B (padrão acadêmico)
COLORS = {
    'rocksdb': '#2C3E50',   # Azul escuro (LSM-Tree)
    'lmdb':    '#E74C3C',   # Vermelho (B+Tree)
}
HATCHES = {
    'rocksdb': '///',
    'lmdb':    '...',
}
LABELS = {
    'rocksdb': 'RocksDB (LSM-Tree)',
    'lmdb':    'LMDB (B+Tree)',
}

WORKLOAD_DESCRIPTIONS = {
    'workloada': 'A: Update Heavy\n(50% Read / 50% Update)',
    'workloadb': 'B: Read Mostly\n(95% Read / 5% Update)',
    'workloadc': 'C: Read Only\n(100% Read)',
    'workloadd': 'D: Read Latest\n(95% Read / 5% Insert)',
    'workloade': 'E: Short Ranges\n(95% Scan / 5% Insert)',
    'workloadf': 'F: Read-Modify-Write\n(50% Read / 50% RMW)',
}


def parse_ycsb_cpp_log(file_path):
    """Parse um arquivo de log do YCSB-cpp e extrai métricas."""
    metrics = {}
    try:
        with open(file_path, 'r') as f:
            for line in f:
                line = line.strip()
                
                # 1. Extrair Throughput e Runtime Final
                if "Run throughput(ops/sec):" in line:
                    val = line.split(":")[-1].strip()
                    metrics['OVERALL_Throughput(ops/sec)'] = float(val)
                elif "Run runtime(sec):" in line:
                    val = line.split(":")[-1].strip()
                    metrics['OVERALL_RunTime(ms)'] = float(val) * 1000.0
                
                # 2. Extrair métricas de operações
                # Formato: [READ: Count=237 Max=26.40 Min=1.47 Avg=2.47 90=2.58 99=12.52 99.9=26.40 99.99=26.40]
                # Pode haver vários blocos [] na mesma linha
                blocks = re.findall(r'\[(\w+(?:-FAILED)?): ([^\]]+)\]', line)
                for op_name, content in blocks:
                    # Limpar nome da operação (remover -FAILED para agregação se necessário, mas mantemos o nome original)
                    clean_op = op_name.replace("-FAILED", "")
                    
                    # Extrair pares Key=Value
                    # Count=237 Max=26.40 ...
                    matches = re.finditer(r'(\w+(?:\.\d+)?)=([\d.]+)', content)
                    for m in matches:
                        stat_name = m.group(1)
                        value = float(m.group(2))
                        
                        # Mapear para nomes de métricas compatíveis com o script original
                        if stat_name == "Count":
                            metrics[f"{clean_op}_Operations"] = value
                        elif stat_name == "Avg":
                            metrics[f"{clean_op}_AverageLatency(us)"] = value
                        elif stat_name == "95": # YCSB-cpp às vezes usa '95', '99', etc.
                            metrics[f"{clean_op}_95thPercentileLatency(us)"] = value
                        elif stat_name == "90":
                            metrics[f"{clean_op}_90thPercentileLatency(us)"] = value
                        elif stat_name == "99":
                            metrics[f"{clean_op}_99thPercentileLatency(us)"] = value

    except FileNotFoundError:
        print(f"  WARN: Arquivo não encontrado: {file_path}")
    except Exception as e:
        print(f"  WARN: Erro ao processar {file_path}: {e}")

    return metrics


def collect_results(run_dir):
    """Coleta todos os resultados de um diretório de execução."""
    results = []
    results_dir = os.path.join(run_dir, 'results')

    if not os.path.exists(results_dir):
        print(f"Diretório de resultados não encontrado: {results_dir}")
        return pd.DataFrame()

    for db_name in os.listdir(results_dir):
        db_dir = os.path.join(results_dir, db_name)
        if not os.path.isdir(db_dir):
            continue

        for filename in sorted(os.listdir(db_dir)):
            if not filename.endswith('_run.log'):
                continue

            match = re.match(r'(\w+)_(workload\w)_run\.log', filename)
            if not match:
                continue

            db = match.group(1)
            workload = match.group(2)

            filepath = os.path.join(db_dir, filename)
            metrics = parse_ycsb_cpp_log(filepath)

            if not metrics or 'OVERALL_Throughput(ops/sec)' not in metrics:
                print(f"  WARN: Sem métricas válidas em {filename}")
                continue

            row = {
                'DB': db,
                'Workload': workload,
            }

            # Extrair métricas-chave
            row['Throughput'] = metrics.get('OVERALL_Throughput(ops/sec)', 0)
            row['Runtime_ms'] = metrics.get('OVERALL_RunTime(ms)', 0)

            # Latências por operação
            for op in ['READ', 'UPDATE', 'INSERT', 'SCAN', 'READ-MODIFY-WRITE']:
                prefix = op
                row[f'{op}_Avg_Lat'] = metrics.get(f'{prefix}_AverageLatency(us)', None)
                row[f'{op}_P95_Lat'] = metrics.get(f'{prefix}_95thPercentileLatency(us)', None)
                # Se P95 não existir, tenta 90
                if row[f'{op}_P95_Lat'] is None:
                    row[f'{op}_P95_Lat'] = metrics.get(f'{prefix}_90thPercentileLatency(us)', None)
                    
                row[f'{op}_P99_Lat'] = metrics.get(f'{prefix}_99thPercentileLatency(us)', None)
                row[f'{op}_Count'] = metrics.get(f'{prefix}_Operations', None)

            results.append(row)

    df = pd.DataFrame(results)
    return df


def plot_throughput(df, charts_dir):
    """Gráfico de barras: throughput por workload, comparando RocksDB vs LMDB."""
    fig, ax = plt.subplots(figsize=(12, 7))

    workloads = sorted(df['Workload'].unique())
    dbs = sorted(df['DB'].unique())
    x = np.arange(len(workloads))
    width = 0.35

    for i, db in enumerate(dbs):
        db_data = df[df['DB'] == db].set_index('Workload')
        values = [db_data.loc[w, 'Throughput'] if w in db_data.index else 0 for w in workloads]
        bars = ax.bar(x + i * width - width/2, values, width,
                      label=LABELS.get(db, db),
                      color=COLORS.get(db, f'C{i}'),
                      hatch=HATCHES.get(db, ''),
                      edgecolor='black',
                      linewidth=0.8)

        # Valores sobre as barras
        for bar, val in zip(bars, values):
            if val > 0:
                ax.text(bar.get_x() + bar.get_width()/2., bar.get_height(),
                        f'{val:,.0f}',
                        ha='center', va='bottom', fontsize=8, fontweight='bold')

    ax.set_xlabel('Workload YCSB', fontsize=13)
    ax.set_ylabel('Throughput (ops/sec)', fontsize=13)
    ax.set_title('Throughput: RocksDB (LSM-Tree) vs LMDB (B+Tree)\nYCSB-cpp — Embedded Key-Value Stores',
                 fontsize=14, fontweight='bold')
    ax.set_xticks(x)
    ax.set_xticklabels([WORKLOAD_DESCRIPTIONS.get(w, w) for w in workloads],
                        fontsize=9)
    ax.legend(fontsize=12, loc='upper right')
    ax.yaxis.set_major_formatter(plt.FuncFormatter(lambda x, p: f'{x:,.0f}'))

    plt.tight_layout()
    path = os.path.join(charts_dir, 'cpp_throughput_comparison.png')
    plt.savefig(path, bbox_inches='tight')
    plt.close()
    print(f"  Generated: {path}")


def plot_latency(df, charts_dir, operation, metric_suffix, title_suffix):
    """Gráfico de barras: latência por workload para uma operação específica."""
    col_name = f'{operation}_{metric_suffix}'
    if col_name not in df.columns:
        return
        
    df_filtered = df.dropna(subset=[col_name])
    df_filtered = df_filtered[df_filtered[col_name] > 0]

    if df_filtered.empty:
        return

    fig, ax = plt.subplots(figsize=(12, 7))

    workloads = sorted(df_filtered['Workload'].unique())
    dbs = sorted(df_filtered['DB'].unique())
    x = np.arange(len(workloads))
    width = 0.35

    for i, db in enumerate(dbs):
        db_data = df_filtered[df_filtered['DB'] == db].set_index('Workload')
        values = [db_data.loc[w, col_name] if w in db_data.index else 0 for w in workloads]
        bars = ax.bar(x + i * width - width/2, values, width,
                      label=LABELS.get(db, db),
                      color=COLORS.get(db, f'C{i}'),
                      hatch=HATCHES.get(db, ''),
                      edgecolor='black',
                      linewidth=0.8)

        for bar, val in zip(bars, values):
            if val > 0:
                ax.text(bar.get_x() + bar.get_width()/2., bar.get_height(),
                        f'{val:,.1f}',
                        ha='center', va='bottom', fontsize=8, fontweight='bold')

    ax.set_xlabel('Workload YCSB', fontsize=13)
    ax.set_ylabel('Latência (μs)', fontsize=13)
    ax.set_title(f'{operation} {title_suffix}: RocksDB (LSM-Tree) vs LMDB (B+Tree)\nYCSB-cpp — Embedded Key-Value Stores',
                 fontsize=14, fontweight='bold')
    ax.set_xticks(x)
    ax.set_xticklabels([WORKLOAD_DESCRIPTIONS.get(w, w) for w in workloads], fontsize=9)
    ax.legend(fontsize=12, loc='upper right')
    ax.yaxis.set_major_formatter(plt.FuncFormatter(lambda x, p: f'{x:,.1f}'))

    plt.tight_layout()
    safe_op = operation.replace('-', '_').lower()
    path = os.path.join(charts_dir, f'cpp_{safe_op}_{metric_suffix.lower()}_comparison.png')
    plt.savefig(path, bbox_inches='tight')
    plt.close()
    print(f"  Generated: {path}")


def plot_summary_table(df, charts_dir):
    """Gera uma tabela-resumo em formato texto e CSV."""
    summary_cols = ['DB', 'Workload', 'Throughput',
                    'READ_Avg_Lat', 'UPDATE_Avg_Lat', 'SCAN_Avg_Lat', 'INSERT_Avg_Lat',
                    'READ_P95_Lat', 'UPDATE_P95_Lat', 'SCAN_P95_Lat']
    available_cols = [c for c in summary_cols if c in df.columns]
    summary = df[available_cols].copy()
    summary = summary.sort_values(['Workload', 'DB'])

    # Salvar CSV
    csv_path = os.path.join(charts_dir, 'cpp_results_summary.csv')
    summary.to_csv(csv_path, index=False)
    print(f"  Generated: {csv_path}")

    # Imprimir tabela
    print("\n" + "=" * 80)
    print("RESUMO DOS RESULTADOS - YCSB-cpp (RocksDB vs LMDB)")
    print("=" * 80)
    print(summary.to_string(index=False))
    print("=" * 80)


def main():
    if len(sys.argv) < 2:
        print("Uso: python3 analyze_cpp_results.py <run_dir>")
        sys.exit(1)

    run_dir = sys.argv[1]

    print(f"\nAnalisando resultados em: {run_dir}")
    print("-" * 50)

    # Coletar resultados
    df = collect_results(run_dir)

    if df.empty:
        print("Nenhum resultado encontrado para analisar.")
        sys.exit(1)

    # Criar diretório de gráficos
    charts_dir = os.path.join(run_dir, 'analysis', 'charts')
    os.makedirs(charts_dir, exist_ok=True)

    # Gerar gráficos
    print("\nGerando gráficos...")

    plot_throughput(df, charts_dir)
    
    for op in ['READ', 'UPDATE', 'INSERT', 'SCAN', 'READ-MODIFY-WRITE']:
        plot_latency(df, charts_dir, op, 'Avg_Lat', 'Latência Média')
        plot_latency(df, charts_dir, op, 'P95_Lat', 'Latência P95')

    plot_summary_table(df, charts_dir)

    print(f"\nAnálise completa! Resultados em: {charts_dir}")


if __name__ == '__main__':
    main()
