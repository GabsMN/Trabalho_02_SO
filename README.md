# TP2 — Sistemas Operacionais (CEFET-MG)

Implementação e experimentos dos três problemas do enunciado `TP2_SO_2026.pdf`:

1. Montanha-russa (um carro e `m` carros);
2. Travessia dos babuínos;
3. Construindo H2O.

## Compilação

```bash
make
```

Gera os executáveis `roller_coaster`, `baboons` e `h2o`.

## Execução rápida

```bash
# Montanha-russa: 1 carro, C=4, 2 voltas, 8 passageiros (modo didático)
./roller_coaster -m 1 -C 4 -R 2 -n 8 -v

# Montanha-russa: m carros, carga proporcional n = 2*m*C
./roller_coaster -m 20 -C 4 -R 20

# Montanha-russa: carga fixa n = 200
./roller_coaster -m 20 -C 4 -n 200 -R 20

# Babuínos: 25 em cada sentido, 10 travessias cada, Tc = 100 ms
./baboons -a 25 -b 25 -k 10 -t 100000

# H2O
./h2o HOH
./h2o OOHHHH -v
```

Todos os programas imprimem uma linha CSV na saída padrão (com cabeçalho).
Use `-o arquivo.csv` para acumular as medições em arquivo.

## Estudos de caso

```bash
# Configuração completa (30 repetições, pode demorar bastante)
./run_experiments.sh

# Teste rápido
REPS=3 MS="1 2 5 10" CS="4" ./run_experiments.sh
```

Os resultados são gravados em `resultados/`:

- `roller_coaster.csv`: uma linha por execução, com `T_s`, vazão, latência,
  violações dos oráculos etc.;
- `baboons.csv`: uma linha por configuração, com espera média/máxima,
  `max_total`, violações e watchdog;
- `time_v.log`: saída de `/usr/bin/time -v` (CPU, trocas de contexto, faults).

Com esses dados, calcule as métricas do enunciado:

```
lambda(m) = m*R*C / T(m)
S(m)      = T(1) / T(m)          (cenário 1)
E(m)      = S(m) / m
overhead  = T(m) / (m*R)         (cenário 3)
```

## Relatório

`relatorio.tex` é o arquivo para importar no Overleaf. Os pontos marcados em
vermelho/`PREENCHER` devem ser substituídos pelo nome dos integrantes, pela URL
pública do repositório e pelas contribuições individuais.

Para regenerar as figuras incluídas no relatório a partir dos CSVs:

```bash
python3 gerar_graficos.py
```

O script grava PDFs (para o Overleaf) e PNGs (para conferência) em
`resultados/graficos/`.
