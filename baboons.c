/*
 * TP2 - Sistemas Operacionais (CEFET-MG)
 * Problema 2: Travessia dos babuinos
 *
 * Compilacao: gcc -O2 -Wall -Wextra -pthread baboons.c -o baboons
 *
 * Uso:
 *   ./baboons -n0 50 -n1 50 -k 10 -tc 100000
 *
 * Sincronizacao:
 *   - turnstile FIFO por numero de bilhete (mutex + variavel de condicao):
 *     garante ausencia de inanicao e Entra em ordem de chegada;
 *   - semaforo de capacidade (5): garante no maximo 5 babuinos na corda;
 *   - variavel g_active: garante que apenas um sentido use a corda por vez.
 *
 * Oraculos independentes (mutex proprio) verificam as invariantes O1 e O2.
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

#define MAX_ON_ROPE 5
#define WATCHDOG_S  10.0

typedef struct {
    int n0, n1, k;
    long tc_us;
    int verbose;
    unsigned seed;
} Config;

typedef struct {
    int id;
    int dir;
    Config *cfg;
    unsigned rseed;
} BaboonArg;

/* ---------- solucao ---------- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static unsigned long g_next_ticket, g_now_serving;
static int g_active;                 /* -1, 0 ou 1                        */
static int g_on_rope;
static int g_count[2];
static sem_t g_capacity;
static long g_completed;
static long g_expected;
static int g_watchdog_flag;
static int g_watchdog_stop;

/* ---------- oraculos (mutex independente da solucao) ---------- */
static pthread_mutex_t g_oracle_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_ora[2];
static int g_max_total;
static long g_violations;
static double g_sum_wait, g_max_wait;
static double g_sum_cross;
static long g_samples;

static double g_t0, g_t1;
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

static void *watchdog_main(void *unused)
{
    (void)unused;
    double last_progress = now_s();
    long last_done = 0;
    for (;;) {
        struct timespec req = { 0, 100000000L };   /* 100 ms */
        nanosleep(&req, NULL);

        pthread_mutex_lock(&g_mu);
        int stop = g_watchdog_stop;
        long done = g_completed;
        pthread_mutex_unlock(&g_mu);

        if (stop) break;
        if (done != last_done) {
            last_done = done;
            last_progress = now_s();
        } else if (now_s() - last_progress >= WATCHDOG_S && done < g_expected) {
            pthread_mutex_lock(&g_oracle_mu);
            g_watchdog_flag = 1;
            pthread_mutex_unlock(&g_oracle_mu);
            fprintf(stderr,
                    "WATCHDOG: nenhuma travessia concluida em %.0f s "
                    "com %ld/%ld pendentes (suspeita de deadlock)\n",
                    WATCHDOG_S, g_expected - done, g_expected);
            last_progress = now_s();
        }
    }
    return NULL;
}

static void cross_once(BaboonArg *a)
{
    Config *c = a->cfg;
    double t_arrive = now_s();

    /* 1) turnstile FIFO: recebe um bilhete e espera a sua vez */
    pthread_mutex_lock(&g_mu);
    unsigned long ticket = g_next_ticket++;
    while (ticket != g_now_serving ||
           (g_on_rope > 0 && g_active != a->dir)) {
        pthread_cond_wait(&g_cv, &g_mu);
    }
    pthread_mutex_unlock(&g_mu);

    /* 2) capacidade da corda (no maximo MAX_ON_ROPE) */
    sem_wait(&g_capacity);

    pthread_mutex_lock(&g_mu);
    if (g_on_rope == 0) g_active = a->dir;
    g_on_rope++;
    g_count[a->dir]++;
    g_now_serving++;               /* proximo bilhete pode avancar */
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);

    /* 3) oraculos: atualizacao e verificacao */
    double t_enter = now_s();
    pthread_mutex_lock(&g_oracle_mu);
    g_ora[a->dir]++;
    int total = g_ora[0] + g_ora[1];
    if (g_ora[0] > 0 && g_ora[1] > 0) g_violations++;   /* O1 */
    if (total > MAX_ON_ROPE) g_violations++;            /* O2 */
    if (total > g_max_total) g_max_total = total;
    double w = t_enter - t_arrive;
    g_sum_wait += w;
    if (w > g_max_wait) g_max_wait = w;
    g_samples++;
    pthread_mutex_unlock(&g_oracle_mu);

    logf_(c, "B%03d (dir %d) entra na corda [total=%d, espera=%.3f ms]\n",
          a->id, a->dir, total, w * 1e3);

    /* 4) travessia: Tc com variacao aleatoria de +/- 20% */
    double frac = (double)rand_r(&a->rseed) / (double)RAND_MAX;
    long us = (long)(c->tc_us * (0.8 + 0.4 * frac));
    double t_begin = now_s();
    sleep_us(us);

    double t_exit = now_s();
    pthread_mutex_lock(&g_oracle_mu);
    g_ora[a->dir]--;
    g_sum_cross += t_exit - t_begin;
    pthread_mutex_unlock(&g_oracle_mu);

    /* 5) liberacao */
    pthread_mutex_lock(&g_mu);
    g_on_rope--;
    g_count[a->dir]--;
    if (g_on_rope == 0) g_active = -1;
    g_completed++;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    sem_post(&g_capacity);

    logf_(c, "B%03d (dir %d) sai da corda\n", a->id, a->dir);
}

static void *baboon_main(void *p)
{
    BaboonArg *a = (BaboonArg *)p;
    for (int i = 0; i < a->cfg->k; ++i) cross_once(a);
    return NULL;
}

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
    c.n0 = 25;
    c.n1 = 25;
    c.k = 10;
    c.tc_us = 100000;
    c.seed = 12345;

    const char *csv_path = NULL;
    int opt;
    while ((opt = getopt(argc, argv, "a:b:k:t:s:o:v")) != -1) {
        switch (opt) {
        case 'a': c.n0 = (int)parse_long(optarg, "n0"); break;
        case 'b': c.n1 = (int)parse_long(optarg, "n1"); break;
        case 'k': c.k = (int)parse_long(optarg, "k"); break;
        case 't': c.tc_us = parse_long(optarg, "Tc"); break;
        case 's': c.seed = (unsigned)parse_long(optarg, "seed"); break;
        case 'o': csv_path = optarg; break;
        case 'v': c.verbose = 1; break;
        default:
            fprintf(stderr,
                "Uso: %s [-n0 A] [-n1 B] [-k K] [-t Tc_us] "
                "[-s SEED] [-o CSV] [-v]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (c.n0 < 0 || c.n1 < 0 || c.k < 1 || (c.n0 + c.n1) < 1) {
        fprintf(stderr, "Parametros invalidos\n");
        return EXIT_FAILURE;
    }

    g_expected = (long)(c.n0 + c.n1) * c.k;
    g_active = -1;
    g_now_serving = 0;
    g_next_ticket = 0;
    if (sem_init(&g_capacity, 0, MAX_ON_ROPE) != 0) {
        perror("sem_init(capacity)");
        return EXIT_FAILURE;
    }

    int total = c.n0 + c.n1;
    pthread_t *th = calloc((size_t)total, sizeof(*th));
    BaboonArg *ba = calloc((size_t)total, sizeof(*ba));
    if (!th || !ba) { perror("calloc"); return EXIT_FAILURE; }

    unsigned rng = c.seed;
    for (int i = 0; i < total; ++i) {
        ba[i].id = i;
        ba[i].dir = (i < c.n0) ? 0 : 1;
        ba[i].cfg = &c;
        ba[i].rseed = rand_r(&rng);
    }

    pthread_t watchdog;
    pthread_create(&watchdog, NULL, watchdog_main, NULL);

    g_t0 = now_s();
    for (int i = 0; i < total; ++i) {
        if (pthread_create(&th[i], NULL, baboon_main, &ba[i]) != 0) {
            perror("pthread_create(baboon)");
            return EXIT_FAILURE;
        }
    }
    for (int i = 0; i < total; ++i) pthread_join(th[i], NULL);
    g_t1 = now_s();

    pthread_mutex_lock(&g_mu);
    g_watchdog_stop = 1;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    pthread_join(watchdog, NULL);
    sem_destroy(&g_capacity);

    double T = g_t1 - g_t0;
    double throughput = (T > 0.0) ? (double)g_expected / T : 0.0;
    double wait_avg = g_samples ? g_sum_wait / (double)g_samples : 0.0;
    double cross_avg = g_samples ? g_sum_cross / (double)g_samples : 0.0;

    const char *header =
        "n0,n1,k,Tc_us,crossings,T_s,throughput,wait_avg_ms,wait_max_ms,"
        "cross_avg_ms,max_total,violations,watchdog\n";
    fputs(header, stdout);
    printf("%d,%d,%d,%ld,%ld,%.6f,%.3f,%.6f,%.6f,%.6f,%d,%ld,%d\n",
           c.n0, c.n1, c.k, c.tc_us, g_expected, T, throughput,
           wait_avg * 1e3, g_max_wait * 1e3, cross_avg * 1e3,
           g_max_total, g_violations, g_watchdog_flag);

    if (csv_path) {
        FILE *f = fopen(csv_path, "a");
        if (!f) {
            perror("fopen(csv)");
        } else {
            if (ftell(f) == 0L) fputs(header, f);
            fprintf(f, "%d,%d,%d,%ld,%ld,%.6f,%.3f,%.6f,%.6f,%.6f,%d,%ld,%d\n",
                    c.n0, c.n1, c.k, c.tc_us, g_expected, T, throughput,
                    wait_avg * 1e3, g_max_wait * 1e3, cross_avg * 1e3,
                    g_max_total, g_violations, g_watchdog_flag);
            fclose(f);
        }
    }

    free(th);
    free(ba);
    return EXIT_SUCCESS;
}
