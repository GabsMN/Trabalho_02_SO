/*
 * TP2 - Sistemas Operacionais (CEFET-MG)
 * Problema 1: Montanha-Russa (1 carro e m carros)
 *
 * Compilacao: gcc -O2 -Wall -Wextra -pthread roller_coaster.c -o roller_coaster
 *
 * Uso:
 *   ./roller_coaster -m 5 -C 4 -R 20 -n 200 -o resultados.csv
 *   ./roller_coaster -m 1 -C 4 -R 3  -n 8 -v        # modo didatico
 *
 * O modo "proporcional" (padrao) usa n = 2*m*C passageiros.
 * Use -n <valor> para o cenario de escala fixa (ex.: n = 200).
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    int m;                 /* numero de carros                    */
    int C;                 /* capacidade de cada carro            */
    int R;                 /* voltas por carro                    */
    long tL_us;            /* duracao de load  (microsegundos)    */
    long tR_us;            /* duracao de run   (microsegundos)    */
    long tU_us;            /* duracao de unload (microsegundos)   */
    int n;                 /* numero de passageiros (-1 => 2mC)   */
    int verbose;
    unsigned seed;
} Config;

typedef struct {
    int id;
    Config *cfg;
} CarArg;

typedef struct {
    int id;
    Config *cfg;
} PassArg;

/* ------------------------------------------------------------------ */
/* Estado global de sincronizacao                                      */
/* ------------------------------------------------------------------ */
static sem_t g_seat;           /* fichas de embarque (C por volta)      */
static sem_t *g_boarded;       /* carro espera C embarques              */
static sem_t *g_depart;        /* passageiro espera autorizacao p/ sair */
static sem_t *g_unboarded;     /* carro espera C desembarques           */
static sem_t *g_load_turn;     /* turno round-robin de embarque         */
static sem_t *g_unload_order;  /* ordem FIFO de desembarque             */

static int g_current_car;      /* carro que esta embarcando no momento  */
static int g_boarding_car;     /* oraculo: -1 se ninguem embarcando     */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static long g_boardings_done;
static long g_target;
static int g_stop;
static int *g_onboard;         /* oraculo: passageiros a bordo por carro*/
static long g_violations;
static long g_max_onboard;

/* Instrumentacao */
static double *g_lat_sum;
static long *g_lat_n;
static double g_t0, g_t1;
static pthread_mutex_t g_stat_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_print_mu = PTHREAD_MUTEX_INITIALIZER;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_us(long us)
{
    if (us <= 0) return;
    struct timespec req;
    req.tv_sec = us / 1000000L;
    req.tv_nsec = (us % 1000000L) * 1000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) { }
}

static void logf_(const Config *c, const char *fmt, ...)
{
    if (!c->verbose) return;
    pthread_mutex_lock(&g_print_mu);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&g_print_mu);
}

/* ------------------------------------------------------------------ */
/* Thread do carro                                                     */
/* ------------------------------------------------------------------ */
static void *car_main(void *p)
{
    CarArg *a = (CarArg *)p;
    Config *c = a->cfg;
    const int i = a->id;

    for (int r = 0; r < c->R; ++r) {
        /* --- load: apenas um carro por vez, em ordem round-robin --- */
        sem_wait(&g_load_turn[i]);

        pthread_mutex_lock(&g_mu);
        g_current_car = i;
        g_boarding_car = i;
        if (g_onboard[i] != 0) g_violations++;   /* oraculo */
        pthread_mutex_unlock(&g_mu);
        logf_(c, "[carro %d carga %2d] load: abre embarque\n", i, r);

        sleep_us(c->tL_us);

        for (int k = 0; k < c->C; ++k) sem_post(&g_seat);
        for (int k = 0; k < c->C; ++k) sem_wait(&g_boarded[i]);

        pthread_mutex_lock(&g_mu);
        g_boarding_car = -1;
        pthread_mutex_unlock(&g_mu);

        /* libera o proximo carro para embarcar; este ja pode correr */
        sem_post(&g_load_turn[(i + 1) % c->m]);

        /* --- run: varios carros podem estar na pista simultaneamente */
        logf_(c, "[carro %d carga %2d] run\n", i, r);
        sleep_us(c->tR_us);

        /* --- unload: respeita a ordem de embarque (FIFO) ----------- */
        sem_wait(&g_unload_order[i]);
        sleep_us(c->tU_us);
        for (int k = 0; k < c->C; ++k) sem_post(&g_depart[i]);
        for (int k = 0; k < c->C; ++k) sem_wait(&g_unboarded[i]);
        logf_(c, "[carro %d carga %2d] unload\n", i, r);

        sem_post(&g_unload_order[(i + 1) % c->m]);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Thread do passageiro                                                */
/* ------------------------------------------------------------------ */
static void *pass_main(void *p)
{
    PassArg *a = (PassArg *)p;
    Config *c = a->cfg;

    for (;;) {
        double t_call = now_s();

        /* espera por uma ficha de embarque (load) */
        sem_wait(&g_seat);

        pthread_mutex_lock(&g_mu);
        if (g_stop || g_boardings_done >= g_target) {
            pthread_mutex_unlock(&g_mu);
            break;
        }
        int car = g_current_car;
        if (g_boarding_car != car) g_violations++;   /* oraculo */
        g_boardings_done++;
        g_onboard[car]++;
        if (g_onboard[car] > g_max_onboard) g_max_onboard = g_onboard[car];
        double lat = now_s() - t_call;
        pthread_mutex_unlock(&g_mu);

        pthread_mutex_lock(&g_stat_mu);
        g_lat_sum[car] += lat;
        g_lat_n[car]++;
        pthread_mutex_unlock(&g_stat_mu);

        logf_(c, "  P%03d embarca no carro %d (espera %.3f ms)\n",
              a->id, car, lat * 1e3);

        /* board() concluido: avisa o carro */
        sem_post(&g_boarded[car]);

        /* so desembarka quando o carro invocar unload */
        sem_wait(&g_depart[car]);

        pthread_mutex_lock(&g_mu);
        g_onboard[car]--;
        pthread_mutex_unlock(&g_mu);
        sem_post(&g_unboarded[car]);

        logf_(c, "  P%03d desembarca do carro %d\n", a->id, car);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */
static long parse_long(const char *s, const char *name)
{
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') {
        fprintf(stderr, "Valor invalido para %s: %s\n", name, s);
        exit(EXIT_FAILURE);
    }
    return v;
}

int main(int argc, char **argv)
{
    Config c;
    memset(&c, 0, sizeof(c));
    c.m = 1;
    c.C = 4;
    c.R = 20;
    c.tL_us = 1000;
    c.tR_us = 10000;
    c.tU_us = 1000;
    c.n = -1;
    c.seed = 12345;

    const char *csv_path = NULL;
    int opt;
    while ((opt = getopt(argc, argv, "m:C:R:l:u:s:n:o:v")) != -1) {
        switch (opt) {
        case 'm': c.m = (int)parse_long(optarg, "m"); break;
        case 'C': c.C = (int)parse_long(optarg, "C"); break;
        case 'R': c.R = (int)parse_long(optarg, "R"); break;
        case 'l': c.tL_us = parse_long(optarg, "tL"); break;
        case 'u': c.tU_us = parse_long(optarg, "tU"); break;
        case 's': c.tR_us = parse_long(optarg, "tR"); break;
        case 'n': c.n = (int)parse_long(optarg, "n"); break;
        case 'o': csv_path = optarg; break;
        case 'v': c.verbose = 1; break;
        default:
            fprintf(stderr,
                "Uso: %s [-m M] [-C CAP] [-R VOLTAS] [-l tL_us] [-s tR_us] "
                "[-u tU_us] [-n N] [-o CSV] [-v]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (c.m < 1 || c.C < 1 || c.R < 1) {
        fprintf(stderr, "m, C e R devem ser >= 1\n");
        return EXIT_FAILURE;
    }
    if (c.n < 0) c.n = 2 * c.m * c.C;    /* cenario proporcional */
    if (c.n < c.C) {
        fprintf(stderr, "n (%d) deve ser >= C (%d)\n", c.n, c.C);
        return EXIT_FAILURE;
    }
    srand(c.seed);

    g_target = (long)c.m * c.R * c.C;
    g_boarding_car = -1;

    g_boarded      = calloc((size_t)c.m, sizeof(*g_boarded));
    g_depart       = calloc((size_t)c.m, sizeof(*g_depart));
    g_unboarded    = calloc((size_t)c.m, sizeof(*g_unboarded));
    g_load_turn    = calloc((size_t)c.m, sizeof(*g_load_turn));
    g_unload_order = calloc((size_t)c.m, sizeof(*g_unload_order));
    g_onboard      = calloc((size_t)c.m, sizeof(*g_onboard));
    g_lat_sum      = calloc((size_t)c.m, sizeof(*g_lat_sum));
    g_lat_n        = calloc((size_t)c.m, sizeof(*g_lat_n));
    if (!g_boarded || !g_depart || !g_unboarded || !g_load_turn ||
        !g_unload_order || !g_onboard || !g_lat_sum || !g_lat_n) {
        perror("calloc");
        return EXIT_FAILURE;
    }

    if (sem_init(&g_seat, 0, 0) != 0) { perror("sem_init(seat)"); return EXIT_FAILURE; }
    for (int i = 0; i < c.m; ++i) {
        if (sem_init(&g_boarded[i], 0, 0) != 0 ||
            sem_init(&g_depart[i], 0, 0) != 0 ||
            sem_init(&g_unboarded[i], 0, 0) != 0 ||
            sem_init(&g_load_turn[i], 0, 0) != 0 ||
            sem_init(&g_unload_order[i], 0, 0) != 0) {
            perror("sem_init");
            return EXIT_FAILURE;
        }
    }
    sem_post(&g_load_turn[0]);      /* primeiro carro embarca */
    sem_post(&g_unload_order[0]);   /* primeiro carro desembarca */

    pthread_t *cars = calloc((size_t)c.m, sizeof(*cars));
    pthread_t *pass = calloc((size_t)c.n, sizeof(*pass));
    CarArg *ca = calloc((size_t)c.m, sizeof(*ca));
    PassArg *pa = calloc((size_t)c.n, sizeof(*pa));
    if (!cars || !pass || !ca || !pa) {
        perror("calloc(threads)");
        return EXIT_FAILURE;
    }

    g_t0 = now_s();
    for (int i = 0; i < c.m; ++i) {
        ca[i].id = i;
        ca[i].cfg = &c;
        if (pthread_create(&cars[i], NULL, car_main, &ca[i]) != 0) {
            perror("pthread_create(carro)");
            return EXIT_FAILURE;
        }
    }
    for (int i = 0; i < c.n; ++i) {
        pa[i].id = i;
        pa[i].cfg = &c;
        if (pthread_create(&pass[i], NULL, pass_main, &pa[i]) != 0) {
            perror("pthread_create(passageiro)");
            return EXIT_FAILURE;
        }
    }

    /* Quando todos os carros terminam, nao ha mais nenhum passageiro a bordo. */
    for (int i = 0; i < c.m; ++i) pthread_join(cars[i], NULL);

    pthread_mutex_lock(&g_mu);
    g_stop = 1;
    pthread_mutex_unlock(&g_mu);

    /* Acorda os passageiros que ainda estao bloqueados esperando uma vaga. */
    for (int i = 0; i < c.n; ++i) sem_post(&g_seat);
    for (int i = 0; i < c.n; ++i) pthread_join(pass[i], NULL);

    g_t1 = now_s();

    double T = g_t1 - g_t0;
    double throughput = (T > 0.0) ? (double)g_target / T : 0.0;
    double lat_sum = 0.0;
    long lat_cnt = 0;
    for (int i = 0; i < c.m; ++i) {
        lat_sum += g_lat_sum[i];
        lat_cnt += g_lat_n[i];
    }
    double lat_avg = (lat_cnt > 0) ? lat_sum / (double)lat_cnt : 0.0;

    const char *header =
        "m,C,n,R,tL_us,tR_us,tU_us,T_s,throughput_pax_s,latency_ms,"
        "violations,max_onboard\n";
    fputs(header, stdout);
    printf("%d,%d,%d,%d,%ld,%ld,%ld,%.6f,%.3f,%.6f,%ld,%ld\n",
           c.m, c.C, c.n, c.R, c.tL_us, c.tR_us, c.tU_us,
           T, throughput, lat_avg * 1e3, g_violations, g_max_onboard);

    if (csv_path) {
        FILE *f = fopen(csv_path, "a");
        if (!f) {
            perror("fopen(csv)");
        } else {
            if (ftell(f) == 0L) fputs(header, f);
            fprintf(f, "%d,%d,%d,%d,%ld,%ld,%ld,%.6f,%.3f,%.6f,%ld,%ld\n",
                    c.m, c.C, c.n, c.R, c.tL_us, c.tR_us, c.tU_us,
                    T, throughput, lat_avg * 1e3, g_violations, g_max_onboard);
            fclose(f);
        }
    }

    for (int i = 0; i < c.m; ++i) {
        sem_destroy(&g_boarded[i]);
        sem_destroy(&g_depart[i]);
        sem_destroy(&g_unboarded[i]);
        sem_destroy(&g_load_turn[i]);
        sem_destroy(&g_unload_order[i]);
    }
    sem_destroy(&g_seat);
    free(g_boarded); free(g_depart); free(g_unboarded);
    free(g_load_turn); free(g_unload_order); free(g_onboard);
    free(g_lat_sum); free(g_lat_n);
    free(cars); free(pass); free(ca); free(pa);
    return EXIT_SUCCESS;
}
