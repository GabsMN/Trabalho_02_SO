#!/usr/bin/env python3
"""Gera as figuras do relatorio a partir dos CSVs de resultados/."""

from pathlib import Path
import csv
import statistics as st

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt


BASE = Path(__file__).resolve().parent
RESULTADOS = BASE / "resultados"
SAIDA = RESULTADOS / "graficos"
SAIDA.mkdir(parents=True, exist_ok=True)


def ler_csv(nome):
    with (RESULTADOS / nome).open(newline="", encoding="utf-8") as arquivo:
        return list(csv.DictReader(arquivo))


def inteiro(linha, chave):
    return int(linha[chave])


def real(linha, chave):
    return float(linha[chave])


def agrupar(linhas, funcao_chave):
    grupos = {}
    for linha in linhas:
        grupos.setdefault(funcao_chave(linha), []).append(linha)
    return grupos


def media(valores):
    return st.mean(valores)


def desvio(valores):
    return st.stdev(valores) if len(valores) > 1 else 0.0


def salvar(figura, nome):
    comuns = {"bbox_inches": "tight"}
    figura.savefig(SAIDA / f"{nome}.pdf", **comuns)
    figura.savefig(SAIDA / f"{nome}.png", dpi=200, **comuns)
    plt.close(figura)


plt.rcParams.update({
    "font.size": 10,
    "axes.titlesize": 11,
    "axes.labelsize": 10,
    "axes.grid": True,
    "grid.alpha": 0.3,
    "axes.spines.top": False,
    "axes.spines.right": False,
    "figure.autolayout": True,
})

roller = ler_csv("roller_coaster.csv")
baboons = ler_csv("baboons.csv")

# ------------------------------- Cenário 1 -------------------------------- #
c1 = agrupar(
    (r for r in roller if inteiro(r, "n") == 200 and inteiro(r, "tL_us") > 0),
    lambda r: inteiro(r, "m"),
)
ms1 = sorted(c1)
T1 = [media([real(r, "T_s") for r in c1[m]]) for m in ms1]
sd1 = [desvio([real(r, "T_s") for r in c1[m]]) for m in ms1]
R1 = inteiro(c1[ms1[0]][0], "R")
C1 = inteiro(c1[ms1[0]][0], "C")
lam1 = [m * R1 * C1 / t for m, t in zip(ms1, T1)]
w1 = [media([real(r, "latency_ms") for r in c1[m]]) for m in ms1]
S1 = [T1[0] / t for t in T1]

fig, ax = plt.subplots(figsize=(7.2, 4.2))
ax.errorbar(ms1, T1, yerr=sd1, fmt="o-", color="#1f77b4",
            ecolor="#1f77b4", capsize=3, linewidth=1.8,
            label=r"$T(m)$ médio $\pm$ 1 desvio")
ax.set_xlabel("Número de carros $m$")
ax.set_ylabel("Tempo total $T$ (s)")
ax.set_title(r"Cenário 1: $n=200$, $C=4$, $R=20$, $r=30$")
ax.set_xticks(ms1)
ax.legend(frameon=False, loc="upper left")
salvar(fig, "cenario1_tempo")

fig, eixos = plt.subplots(1, 3, figsize=(12.5, 3.9))
eixos[0].plot(ms1, lam1, "o-", color="#1f77b4", linewidth=1.8)
eixos[0].set_ylabel(r"Vazão $\lambda$ (pax/s)")
eixos[0].set_title("Vazão")
eixos[1].plot(ms1, w1, "s-", color="#d62728", linewidth=1.8)
eixos[1].set_ylabel(r"Espera média $\overline{w}$ (ms)")
eixos[1].set_title("Latência")
eixos[2].plot(ms1, S1, "D-", color="#2ca02c", linewidth=1.8, label="Medido")
eixos[2].plot(ms1, ms1, "--", color="0.45", linewidth=1.4, label=r"Ideal $S=m$")
eixos[2].set_yscale("log")
eixos[2].set_ylabel("Speedup $S$ (escala log)")
eixos[2].set_title("Speedup")
eixos[2].legend(frameon=False, loc="upper left")
for ax in eixos:
    ax.set_xlabel("Número de carros $m$")
    ax.set_xticks(ms1)
fig.suptitle("Cenário 1: métricas derivadas de $T(m)$")
salvar(fig, "cenario1_metricas")

# ------------------------------- Babuínos --------------------------------- #
grupos_bab = agrupar(
    baboons,
    lambda r: (inteiro(r, "n0"), inteiro(r, "n1")),
)
chaves = sorted(grupos_bab, key=lambda chave: sum(chave))
cargas = [sum(chave) for chave in chaves]
Tb = [media([real(r, "T_s") for r in grupos_bab[chave]]) for chave in chaves]
lamb = [media([real(r, "throughput") for r in grupos_bab[chave]]) for chave in chaves]
wb = [media([real(r, "wait_avg_ms") for r in grupos_bab[chave]]) for chave in chaves]
sdw = [desvio([real(r, "wait_avg_ms") for r in grupos_bab[chave]]) for chave in chaves]
amostras_w = [[real(r, "wait_avg_ms") for r in grupos_bab[chave]] for chave in chaves]
tc_s = real(grupos_bab[chaves[0]][0], "Tc_us") / 1e6
limite = 5.0 / tc_s

fig, eixos = plt.subplots(1, 3, figsize=(12.5, 3.9))
eixos[0].plot(cargas, lamb, "o-", color="#1f77b4", linewidth=1.8)
eixos[0].axhline(limite, linestyle="--", color="0.45", linewidth=1.3,
                 label=rf"Limite $5/T_c={limite:.0f}$")
eixos[0].set_ylabel("Vazão (travessias/s)")
eixos[0].set_title("Vazão")
eixos[0].legend(frameon=False, loc="lower right")
eixos[1].errorbar(cargas, wb, yerr=sdw, fmt="s-", color="#d62728",
                  capsize=3, linewidth=1.8)
eixos[1].set_ylabel("Espera média (ms)")
eixos[1].set_title("Espera média")
eixos[2].boxplot(amostras_w, tick_labels=[str(c) for c in cargas],
                 showfliers=False, patch_artist=True,
                 boxprops={"facecolor": "#c6dbef"})
eixos[2].set_ylabel("Espera média por execução (ms)")
eixos[2].set_title("Dispersão das 30 execuções")
for ax in eixos:
    ax.set_xlabel("Babuínos ($n_0+n_1$)")
    ax.set_xticks(cargas)
fig.suptitle("Babuínos: carga crescente ($K=10$, $T_c=100$ ms)")
salvar(fig, "baboons_desempenho")

print("Figuras geradas em:", SAIDA)
for arquivo in sorted(SAIDA.glob("*")):
    print(" ", arquivo.name)
