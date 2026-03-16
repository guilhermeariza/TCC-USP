#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Analise dos resultados do micro-benchmark C: B-Tree vs B+Tree vs LSM-Tree.
Le arquivos CSV gerados pelo benchmark e produz graficos comparativos.

Uso:
    python analyze_micro.py                          # Busca CSVs nos 3 discos padrao
    python analyze_micro.py results1.csv results2.csv  # CSVs especificos
    python analyze_micro.py --single results.csv     # Um unico CSV
"""

import sys
import os
import pandas as pd
import matplotlib.pyplot as plt
import matplotlib.ticker as ticker
import numpy as np

# ======================================================================
# Configuracao de estilo academico (fundo branco, distinguivel em P&B)
# ======================================================================
plt.rcParams.update({
    'figure.facecolor': 'white',
    'axes.facecolor': 'white',
    'axes.grid': True,
    'grid.alpha': 0.3,
    'font.size': 11,
    'axes.titlesize': 13,
    'axes.labelsize': 11,
    'legend.fontsize': 10,
    'figure.dpi': 150,
    'savefig.dpi': 150,
})

# Cores e hatches distinguiveis em P&B
COLORS = {
    'btree':  '#2c3e50',  # azul escuro
    'bptree': '#7f8c8d',  # cinza medio
    'lsm':    '#ecf0f1',  # cinza claro
}
HATCHES = {
    'btree':  '',
    'bptree': '///',
    'lsm':    'xxx',
}
LABELS = {
    'btree':  'B-Tree',
    'bptree': 'B+Tree',
    'lsm':    'LSM-Tree',
}

WORKLOAD_NAMES = {
    'A': 'A (50/50 R/W)',
    'B': 'B (95/5 R/W)',
    'C': 'C (100% Read)',
    'D': 'D (Read Latest)',
    'E': 'E (Range Scan)',
    'F': 'F (Read-Mod-Write)',
}

DISK_LABELS = {
    'C:/c-comparison': 'NVMe',
    'C:\\c-comparison': 'NVMe',
    'D:/c-comparison': 'SSD SATA',
    'D:\\c-comparison': 'SSD SATA',
    'E:/c-comparison': 'HDD',
    'E:\\c-comparison': 'HDD',
    '/data': 'Docker',
}

STRUCTURES = ['btree', 'bptree', 'lsm']


def load_csvs(paths):
    """Carrega e concatena multiplos CSVs de resultado."""
    frames = []
    for p in paths:
        if os.path.isfile(p):
            df = pd.read_csv(p)
            frames.append(df)
            print(f"  Carregado: {p} ({len(df)} linhas)")
        else:
            print(f"  Aviso: {p} nao encontrado, pulando.")
    if not frames:
        print("Erro: nenhum CSV encontrado.")
        sys.exit(1)
    return pd.concat(frames, ignore_index=True)


def normalize_disk(data_dir):
    """Converte caminho do disco para label legivel."""
    d = str(data_dir).replace('\\', '/').rstrip('/')
    for key, label in DISK_LABELS.items():
        if key.replace('\\', '/').rstrip('/') in d:
            return label
    return os.path.basename(d) or data_dir


def fmt_number(x):
    """Formata numero grande com separador de milhar."""
    if x >= 1_000_000:
        return f'{x/1_000_000:.1f}M'
    if x >= 1_000:
        return f'{x/1_000:.1f}K'
    return f'{x:.0f}'


# ======================================================================
# Graficos
# ======================================================================

def plot_throughput_by_workload(df, charts_dir, disk_label=None):
    """Grafico de barras: throughput por workload, agrupado por estrutura."""
    suffix = f'_{disk_label}' if disk_label else ''
    title_suffix = f' ({disk_label})' if disk_label else ''

    fig, ax = plt.subplots(figsize=(12, 6))
    workloads = sorted(df['workload'].unique())
    x = np.arange(len(workloads))
    width = 0.25

    for i, st in enumerate(STRUCTURES):
        sub = df[df['structure'] == st]
        vals = [sub[sub['workload'] == w]['throughput_ops_sec'].values[0]
                if len(sub[sub['workload'] == w]) > 0 else 0
                for w in workloads]
        bars = ax.bar(x + i * width, vals, width,
                      label=LABELS[st], color=COLORS[st],
                      hatch=HATCHES[st], edgecolor='black', linewidth=0.5)
        for bar, v in zip(bars, vals):
            if v > 0:
                ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height(),
                        fmt_number(v), ha='center', va='bottom', fontsize=8)

    ax.set_xlabel('Workload')
    ax.set_ylabel('Throughput (ops/sec)')
    ax.set_title(f'Throughput por Workload{title_suffix}')
    ax.set_xticks(x + width)
    ax.set_xticklabels([WORKLOAD_NAMES.get(w, w) for w in workloads], rotation=15)
    ax.legend()
    ax.set_yscale('log')
    ax.yaxis.set_major_formatter(ticker.FuncFormatter(lambda y, _: fmt_number(y)))

    path = os.path.join(charts_dir, f'throughput_workload{suffix}.png')
    fig.savefig(path)
    plt.close(fig)
    print(f"  Gerado: {path}")


def plot_latency_percentiles(df, charts_dir, disk_label=None):
    """Grafico de barras agrupadas: latencia avg, p50, p95, p99 por estrutura e workload."""
    suffix = f'_{disk_label}' if disk_label else ''
    title_suffix = f' ({disk_label})' if disk_label else ''

    metrics = [('avg_lat_us', 'Avg'), ('p50_lat_us', 'P50'),
               ('p95_lat_us', 'P95'), ('p99_lat_us', 'P99')]

    workloads = sorted(df['workload'].unique())

    for st in STRUCTURES:
        sub = df[df['structure'] == st]
        if sub.empty:
            continue

        fig, ax = plt.subplots(figsize=(12, 5))
        x = np.arange(len(workloads))
        n_metrics = len(metrics)
        width = 0.8 / n_metrics
        grays = ['#2c3e50', '#7f8c8d', '#bdc3c7', '#ecf0f1']

        for j, (col, label) in enumerate(metrics):
            vals = [sub[sub['workload'] == w][col].values[0]
                    if len(sub[sub['workload'] == w]) > 0 else 0
                    for w in workloads]
            ax.bar(x + j * width, vals, width, label=label,
                   color=grays[j], edgecolor='black', linewidth=0.5)

        ax.set_xlabel('Workload')
        ax.set_ylabel('Latencia (us)')
        ax.set_title(f'Latencia {LABELS[st]}{title_suffix}')
        ax.set_xticks(x + width * (n_metrics - 1) / 2)
        ax.set_xticklabels([WORKLOAD_NAMES.get(w, w) for w in workloads], rotation=15)
        ax.legend()
        ax.set_yscale('log')
        ax.yaxis.set_major_formatter(ticker.FuncFormatter(lambda y, _: f'{y:.0f}'))

        path = os.path.join(charts_dir, f'latency_{st}{suffix}.png')
        fig.savefig(path)
        plt.close(fig)
        print(f"  Gerado: {path}")


def plot_waf_comparison(df, charts_dir, disk_label=None):
    """Grafico de barras: WAF por workload e estrutura."""
    suffix = f'_{disk_label}' if disk_label else ''
    title_suffix = f' ({disk_label})' if disk_label else ''

    # Filtrar workloads com WAF > 0 (workloads com escrita)
    write_wl = df[df['waf'] > 0]['workload'].unique()
    if len(write_wl) == 0:
        # Se nenhum WAF > 0, usar workloads com log_bytes > 0
        write_wl = df[df['log_bytes'] > 0]['workload'].unique()
    workloads = sorted(write_wl) if len(write_wl) > 0 else sorted(df['workload'].unique())

    fig, ax = plt.subplots(figsize=(10, 5))
    x = np.arange(len(workloads))
    width = 0.25

    for i, st in enumerate(STRUCTURES):
        sub = df[df['structure'] == st]
        vals = [sub[sub['workload'] == w]['waf'].values[0]
                if len(sub[sub['workload'] == w]) > 0 else 0
                for w in workloads]
        bars = ax.bar(x + i * width, vals, width,
                      label=LABELS[st], color=COLORS[st],
                      hatch=HATCHES[st], edgecolor='black', linewidth=0.5)
        for bar, v in zip(bars, vals):
            if v > 0:
                ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height(),
                        f'{v:.1f}', ha='center', va='bottom', fontsize=9)

    ax.set_xlabel('Workload')
    ax.set_ylabel('WAF (Write Amplification Factor)')
    ax.set_title(f'Write Amplification Factor{title_suffix}')
    ax.set_xticks(x + width)
    ax.set_xticklabels([WORKLOAD_NAMES.get(w, w) for w in workloads], rotation=15)
    ax.legend()

    path = os.path.join(charts_dir, f'waf_comparison{suffix}.png')
    fig.savefig(path)
    plt.close(fig)
    print(f"  Gerado: {path}")


def plot_throughput_by_disk(df, charts_dir):
    """Grafico comparando throughput da mesma estrutura/workload entre discos diferentes."""
    disks = df['disk_label'].unique()
    if len(disks) < 2:
        print("  Pular grafico por disco: apenas 1 disco encontrado.")
        return

    # Selecionar workloads representativos: A (mixed) e E (range scan)
    for wl in ['A', 'E']:
        sub = df[df['workload'] == wl]
        if sub.empty:
            continue

        fig, ax = plt.subplots(figsize=(10, 5))
        x = np.arange(len(disks))
        width = 0.25

        for i, st in enumerate(STRUCTURES):
            st_sub = sub[sub['structure'] == st]
            vals = [st_sub[st_sub['disk_label'] == d]['throughput_ops_sec'].values[0]
                    if len(st_sub[st_sub['disk_label'] == d]) > 0 else 0
                    for d in disks]
            bars = ax.bar(x + i * width, vals, width,
                          label=LABELS[st], color=COLORS[st],
                          hatch=HATCHES[st], edgecolor='black', linewidth=0.5)
            for bar, v in zip(bars, vals):
                if v > 0:
                    ax.text(bar.get_x() + bar.get_width() / 2, bar.get_height(),
                            fmt_number(v), ha='center', va='bottom', fontsize=8)

        ax.set_xlabel('Disco')
        ax.set_ylabel('Throughput (ops/sec)')
        wl_name = WORKLOAD_NAMES.get(wl, wl)
        ax.set_title(f'Throughput por Disco - Workload {wl_name}')
        ax.set_xticks(x + width)
        ax.set_xticklabels(disks)
        ax.legend()

        path = os.path.join(charts_dir, f'throughput_disk_wl{wl}.png')
        fig.savefig(path)
        plt.close(fig)
        print(f"  Gerado: {path}")


def generate_summary_table(df):
    """Gera tabela resumo em formato markdown."""
    lines = []
    lines.append("| Estrutura | Workload | Throughput (ops/sec) | Avg Lat (us) | P95 Lat (us) | P99 Lat (us) | WAF |")
    lines.append("|-----------|----------|---------------------:|-------------:|-------------:|-------------:|----:|")

    for st in STRUCTURES:
        for wl in sorted(df['workload'].unique()):
            row = df[(df['structure'] == st) & (df['workload'] == wl)]
            if row.empty:
                continue
            r = row.iloc[0]
            lines.append(
                f"| {LABELS[st]:9s} | {WORKLOAD_NAMES.get(wl, wl):20s} | "
                f"{r['throughput_ops_sec']:>19,.2f} | "
                f"{r['avg_lat_us']:>12.1f} | "
                f"{r['p95_lat_us']:>12.1f} | "
                f"{r['p99_lat_us']:>12.1f} | "
                f"{r['waf']:>5.2f} |"
            )

    return '\n'.join(lines)


# ======================================================================
# Main
# ======================================================================

def main():
    # Caminhos padrao dos 3 discos
    default_paths = [
        'C:/c-comparison/results.csv',
        'D:/c-comparison/results.csv',
        'E:/c-comparison/results.csv',
    ]

    # Parsing de argumentos simples
    if len(sys.argv) > 1:
        if sys.argv[1] == '--single':
            csv_paths = [sys.argv[2]]
        else:
            csv_paths = sys.argv[1:]
    else:
        csv_paths = default_paths

    print("=" * 60)
    print("  Analise dos Micro-Benchmarks: B-Tree vs B+Tree vs LSM-Tree")
    print("=" * 60)

    # Carregar dados
    print("\nCarregando CSVs...")
    df = load_csvs(csv_paths)

    # Adicionar label do disco
    df['disk_label'] = df['data_dir'].apply(normalize_disk)

    # Diretorio de saida
    script_dir = os.path.dirname(os.path.abspath(__file__))
    charts_dir = os.path.join(script_dir, 'charts')
    os.makedirs(charts_dir, exist_ok=True)

    print(f"\nGraficos serao salvos em: {charts_dir}")
    print(f"Discos encontrados: {', '.join(df['disk_label'].unique())}")
    print(f"Estruturas: {', '.join(df['structure'].unique())}")
    print(f"Workloads: {', '.join(sorted(df['workload'].unique()))}")

    # Gerar graficos por disco
    disks = df['disk_label'].unique()
    for disk in disks:
        disk_df = df[df['disk_label'] == disk]
        print(f"\n--- Graficos para {disk} ---")
        plot_throughput_by_workload(disk_df, charts_dir, disk)
        plot_latency_percentiles(disk_df, charts_dir, disk)
        plot_waf_comparison(disk_df, charts_dir, disk)

    # Grafico comparativo entre discos
    if len(disks) > 1:
        print(f"\n--- Graficos comparativos entre discos ---")
        plot_throughput_by_disk(df, charts_dir)

    # Tabela resumo
    print("\n--- Tabela resumo (markdown) ---")
    for disk in disks:
        disk_df = df[df['disk_label'] == disk]
        print(f"\n### {disk}\n")
        print(generate_summary_table(disk_df))

    # Salvar tabela em arquivo
    summary_path = os.path.join(script_dir, 'summary_tables.md')
    with open(summary_path, 'w', encoding='utf-8') as f:
        f.write("# Tabelas Resumo dos Micro-Benchmarks\n\n")
        for disk in disks:
            disk_df = df[df['disk_label'] == disk]
            f.write(f"## {disk}\n\n")
            f.write(generate_summary_table(disk_df))
            f.write("\n\n")
    print(f"\nTabelas salvas em: {summary_path}")

    print("\n" + "=" * 60)
    print("  Analise concluida!")
    print("=" * 60)


if __name__ == '__main__':
    main()
