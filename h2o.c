/*
 * TP2 - Sistemas Operacionais (CEFET-MG)
 * Problema 3: Construindo H2O
 *
 * Compilacao: gcc -O2 -Wall -Wextra -pthread h2o.c -o h2o
 *
 * Uso:
 *   ./h2o HOH
 *   ./h2o OOHHHH -v
 *   ./h2o HHOHHOOHHOH -d 200
 *
 * A sequencia de entrada e formada por 'H' e 'O'. A saida imprime a ordem
 * em que as threads invocaram bond(). Cada bloco de 3 caracteres deve ter
 * exatamente 1 'O' e 2 'H'.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char type;
    int id;
    int delay_us;
} AtomArg;

/* ---------- sincronizacao ---------- */
static sem_t g_sem_h;          /* H esperando por um O                  */
static sem_t g_sem_o;          /* O esperando por dois H                 */
static sem_t g_count_mu;       /* protege h_wait e o_wait                */
static sem_t g_form_gate;      /* uma molecula por vez na fase de bond   */

static pthread_mutex_t g_bond_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_bond_cv = PTHREAD_COND_INITIALIZER;
static int h_wait;             /* H bloqueados esperando um O            */
static int o_wait;             /* O bloqueados esperando dois H          */
static int g_gen;              /* geracao (molecula) atual               */
static int g_bonded;           /* bonds ja realizados na geracao atual   */

static char *g_log;            /* ordem dos bond()                       */
static int g_log_n;
static int g_log_cap;
static int g_verbose;
static pthread_mutex_t g_print_mu = PTHREAD_MUTEX_INITIALIZER;

static void sleep_us(long us)
{
    if (us <= 0) return;
    struct timespec req;
    req.tv_sec = us / 1000000L;
    req.tv_nsec = (us % 1000000L) * 1000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) { }
}

/*
 * Chamado imediatamente apos a thread ser liberada da barreira.
 * Registra o bond() e espera que as 3 threads da mesma molecula tenham
 * chamado bond() antes de permitir a geracao seguinte.
 */
static void bond_phase(char type, int id, int my_gen)
{
    pthread_mutex_lock(&g_bond_mu);

    if (g_verbose) {
        pthread_mutex_lock(&g_print_mu);
        printf("[bond] %c (thread %02d, molecula %d)\n", type, id, my_gen);
        pthread_mutex_unlock(&g_print_mu);
    }
    if (g_log_n < g_log_cap) g_log[g_log_n++] = type;

    g_bonded++;
    if (g_bonded == 3) {
        g_bonded = 0;
        g_gen++;
        pthread_cond_broadcast(&g_bond_cv);
    }
    while (my_gen >= g_gen) {
        pthread_cond_wait(&g_bond_cv, &g_bond_mu);
    }
    pthread_mutex_unlock(&g_bond_mu);
}

static void arrive(AtomArg *a)
{
    int made_molecule = 0;

    /* 1) atualiza a contagem de esperando e verifica se fecha um trio */
    sem_wait(&g_count_mu);
    if (a->type == 'H') h_wait++;
    else                o_wait++;
    if (h_wait >= 2 && o_wait >= 1) {
        h_wait -= 2;
        o_wait -= 1;
        made_molecule = 1;
    }
    sem_post(&g_count_mu);

    if (made_molecule) {
        /*
         * Esta thread e a "formadora" da molecula: ela reserva a fase de
         * bond, acorda as outras duas e tambem participa do bond().
         */
        sem_wait(&g_form_gate);
        pthread_mutex_lock(&g_bond_mu);
        int my_gen = g_gen;
        pthread_mutex_unlock(&g_bond_mu);

        /*
         * A formadora NAO disputa as proprias fichas: ela ja faz parte do
         * trio. Posta somente as fichas das outras duas threads reservadas
         * e entra direto em bond_phase(). Caso ela tentasse sem_wait() no
         * proprio semaforo, outras threads ja bloqueadas poderiam consumir
         * a ficha e a formadora ficaria presa para sempre (deadlock).
         */
        if (a->type == 'H') {
            sem_post(&g_sem_h);   /* o outro H reservado */
            sem_post(&g_sem_o);   /* o O reservado       */
        } else {
            sem_post(&g_sem_h);   /* primeiro H reservado */
            sem_post(&g_sem_h);   /* segundo H reservado  */
        }

        bond_phase(a->type, a->id, my_gen);
        sem_post(&g_form_gate);
    } else {
        if (a->type == 'H') sem_wait(&g_sem_h);
        else                sem_wait(&g_sem_o);

        pthread_mutex_lock(&g_bond_mu);
        int my_gen = g_gen;
        pthread_mutex_unlock(&g_bond_mu);

        bond_phase(a->type, a->id, my_gen);
    }
}

static void *atom_main(void *p)
{
    AtomArg *a = (AtomArg *)p;
    sleep_us(a->delay_us);
    arrive(a);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *seq = "HOH";
    g_verbose = 0;
    int delay_us = 0;

    if (argc > 1 && argv[1][0] != '-') seq = argv[1];
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-v") == 0) g_verbose = 1;
        if (strcmp(argv[i], "-d") == 0 && i + 1 < argc)
            delay_us = (int)strtol(argv[++i], NULL, 10);
    }

    size_t len = strlen(seq);
    int nH = 0, nO = 0;
    for (size_t i = 0; i < len; ++i) {
        if (seq[i] == 'H') nH++;
        else if (seq[i] == 'O') nO++;
        else {
            fprintf(stderr, "Entrada invalida: use apenas H e O\n");
            return EXIT_FAILURE;
        }
    }
    if (nH != 2 * nO || nO == 0) {
        fprintf(stderr,
            "Entrada desbalanceada: %d H e %d O (necessario nH = 2*nO)\n",
            nH, nO);
        return EXIT_FAILURE;
    }

    h_wait = 0;
    o_wait = 0;
    g_gen = 0;
    g_bonded = 0;
    g_log_n = 0;
    g_log_cap = (int)len;
    g_log = calloc(len, sizeof(char));
    AtomArg *args = calloc(len ? len : 1, sizeof(*args));
    pthread_t *th = calloc(len ? len : 1, sizeof(*th));
    if (!g_log || !args || !th) { perror("calloc"); return EXIT_FAILURE; }

    if (sem_init(&g_sem_h, 0, 0) != 0 ||
        sem_init(&g_sem_o, 0, 0) != 0 ||
        sem_init(&g_count_mu, 0, 1) != 0 ||
        sem_init(&g_form_gate, 0, 1) != 0) {
        perror("sem_init");
        return EXIT_FAILURE;
    }

    unsigned rng = 12345u;
    for (size_t i = 0; i < len; ++i) {
        args[i].type = seq[i];
        args[i].id = (int)i;
        args[i].delay_us = delay_us ? (int)(rand_r(&rng) % (unsigned)delay_us) : 0;
        if (pthread_create(&th[i], NULL, atom_main, &args[i]) != 0) {
            perror("pthread_create");
            return EXIT_FAILURE;
        }
    }
    for (size_t i = 0; i < len; ++i) pthread_join(th[i], NULL);

    printf("entrada: %s\n", seq);
    printf("ordem dos bond(): %.*s\n", g_log_n, g_log);
    printf("moleculas formadas: %d\n", g_gen);

    int ok = (g_log_n == 3 * g_gen);
    for (int g = 0; ok && g < g_gen; ++g) {
        int cH = 0, cO = 0;
        for (int k = 0; k < 3; ++k) {
            char ch = g_log[g * 3 + k];
            if (ch == 'H') cH++;
            else if (ch == 'O') cO++;
        }
        if (cH != 2 || cO != 1) ok = 0;
        printf("  grupo %2d: %c%c%c  %s\n", g,
               g_log[g * 3], g_log[g * 3 + 1], g_log[g * 3 + 2],
               (cH == 2 && cO == 1) ? "OK" : "INVALIDO");
    }
    printf("validacao: %s\n", ok ? "OK" : "FALHOU");

    sem_destroy(&g_sem_h);
    sem_destroy(&g_sem_o);
    sem_destroy(&g_count_mu);
    sem_destroy(&g_form_gate);
    free(g_log);
    free(args);
    free(th);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
