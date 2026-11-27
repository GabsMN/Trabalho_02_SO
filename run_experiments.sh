#!/usr/bin/env bash
# TP2 - Sistemas Operacionais
# Executa os estudos de caso do Problema 1 (montanha-russa) e do
# Problema 2 (babuinos), gerando CSVs em resultados/.
#
# Variaveis configuraveis (valor padrao entre parenteses):
#   REPS (30)      - repeticoes por configuracao
#   MS             - valores de m
#   CS             - valores de C (sensibilidade)
#   TC_US (100000) - duracao da travessia do babuino, em us
#   K (10)         - travessias por babuino
#
# Exemplo rapido (menos repeticoes):
#   REPS=3 MS="1 2 5" CS="4" ./run_experiments.sh

set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$DIR/resultados"

REPS="${REPS:-30}"
MS="${MS:-1 2 5 10 15 20 25 30 40 50}"
CS="${CS:-4 2 8}"
TC_US="${TC_US:-100000}"
K="${K:-10}"

ROLLER="$DIR/roller_coaster"
BABOON="$DIR/baboons"
CSV_ROLLER="${CSV_ROLLER:-$DIR/resultados/roller_coaster.csv}"
CSV_BABOON="${CSV_BABOON:-$DIR/resultados/baboons.csv}"
TIMELOG="${TIMELOG:-$DIR/resultados/time_v.log}"

if [[ ! -x "$ROLLER" || ! -x "$BABOON" ]]; then
    echo "Compilando primeiro..." >&2
    make -C "$DIR" all >/dev/null
fi

run_roller() {
    local label="$1"; shift
    echo "  $label  (m=$1, C=$2) ..."
    for (( r = 1; r <= REPS; r++ )); do
        "$ROLLER" "$@" -o "$CSV_ROLLER" >/dev/null
    done
    if [[ -x /usr/bin/time ]]; then
        /usr/bin/time -v -a -o "$TIMELOG" "$ROLLER" "$@" >/dev/null 2>&1 || true
    fi
}

echo "== Cenario 1: escala fixa de passageiros (n = 200, C = 4) =="
for m in $MS; do
    if (( m * 4 <= 200 )); then
        run_roller "cenario1" -m "$m" -C 4 -n 200 -R 20 -l 1000 -s 10000 -u 1000
    fi
done

echo "== Cenario 2: escala proporcional (n = 2*m*C) =="
for c in $CS; do
    for m in $MS; do
        run_roller "cenario2" -m "$m" -C "$c" -R 20 -l 1000 -s 10000 -u 1000
    done
done

echo "== Cenario 3: sem trabalho simulado (tL = tR = tU = 0) =="
for m in $MS; do
    run_roller "cenario3" -m "$m" -C 4 -R 20 -l 0 -s 0 -u 0
done

echo "== Babuinos: variacao de carga =="
for total in 10 50 100 200; do
    n0=$(( total / 2 ))
    n1=$(( total - n0 ))
    echo "  n0=$n0 n1=$n1 k=$K Tc=${TC_US}us ..."
    for (( r = 1; r <= REPS; r++ )); do
        "$BABOON" -a "$n0" -b "$n1" -k "$K" -t "$TC_US" -o "$CSV_BABOON" >/dev/null
    done
done

echo "Concluido. Arquivos:"
echo "  $CSV_ROLLER"
echo "  $CSV_BABOON"
echo "  $TIMELOG"
