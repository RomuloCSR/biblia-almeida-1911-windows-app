/* =============================================================================
 * comparar.c — motor original × kernel, entrada por entrada, e o tempo de cada um.
 *
 * O que faz: monta 7 conjuntos de entrada a partir dos 1189 capítulos e passa cada
 *            entrada pelo motor original (atualizar_ortografia) e pelo kernel
 *            (bk_atualizar / bk_verso). Compara byte a byte e mostra a 1ª diferença.
 *              A versos limpos (31104)          E linhas cruas do .md, sem limpar
 *              B palavras únicas (31025)        F textos longos, perto de MAX_LINHA
 *              C versos em MAIÚSCULAS ASCII       (testa o "não coube: fica igual")
 *              D Iniciais Maiúsculas            G bk_verso × limpar + atualizar do motor
 *            C, D, E e F não existem na Bíblia: exercitam regras com maiúscula, o
 *            Markdown cru e os limites de tamanho, para a prova não depender só do texto.
 * Por quê:   prova de que o kernel dá exatamente o mesmo texto que o motor, e quanto
 *            tempo cada um leva (melhor de 3 rodadas no conjunto A).
 * Compilar:  gcc -O2 -w -I. -I<pasta do motor> teste/comparar.c teste/motor_original_tu.c biblia_kernel.c -o teste/comparar.exe
 * Uso:       comparar <pasta textos>     (sai 0 = tudo igual, 1 = alguma diferença)
 * Data:      27/11/2026. Fonte: bench_fast.c do protótipo (biblia-build/kernel_rev).
 * ============================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "biblia_kernel.h"

#define MAXL 8192
void motor_original_atualizar(char *texto);
void motor_original_limpar(const char *origem, char *destino);

typedef struct { char **s; long n, cap; } Lista;
static void lista_add(Lista *l, const char *s) {
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 65536; l->s = realloc(l->s, (size_t)l->cap * sizeof(char *)); }
    size_t k = strlen(s) + 1; l->s[l->n] = malloc(k); memcpy(l->s[l->n], s, k); l->n++;
}

#ifdef _WIN32
#include <windows.h>
static double agora(void) {
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}
#else
static double agora(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
#endif

static char *ler_arquivo(const char *caminho, size_t *n) {
    FILE *f = fopen(caminho, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long t = ftell(f); fseek(f, 0, SEEK_SET);
    char *d = malloc((size_t)t + 1);
    *n = fread(d, 1, (size_t)t, f); d[*n] = '\0'; fclose(f);
    return d;
}

/* palavras únicas, do mesmo jeito de varredura.c */
#define CAP_HASH 524288
static char *hash_pal[CAP_HASH];
static int eh_sep(unsigned char c) {
    return c == ' ' || c == ',' || c == '.' || c == ';' || c == ':' || c == '!' ||
           c == '?' || c == '(' || c == ')' || c == '"' || c == '\t' || c == '\0';
}
static void juntar_palavras(const char *texto, Lista *pal) {
    char p[256]; int k = 0;
    for (int i = 0;; i++) {
        unsigned char c = (unsigned char)texto[i];
        if (eh_sep(c)) {
            if (k > 0) {
                p[k] = 0;
                unsigned long h = 2166136261UL; for (const char *q = p; *q; q++) { h ^= (unsigned char)*q; h *= 16777619UL; }
                unsigned long j = h & (CAP_HASH - 1);
                while (hash_pal[j] && strcmp(hash_pal[j], p)) j = (j + 1) & (CAP_HASH - 1);
                if (!hash_pal[j]) { lista_add(pal, p); hash_pal[j] = pal->s[pal->n - 1]; }
                k = 0;
            }
            if (c == 0) break;
        } else if (k < 250) p[k++] = (char)c;
    }
}

/* um conjunto: motor × kernel; modo 0 = texto, 1 = palavra (" p " e tira as pontas) */
static long comparar(const char *nome, const Lista *l, int modo) {
    static char a[MAXL], b[MAXL];
    long dif = 0;
    for (long i = 0; i < l->n; i++) {
        if (modo == 1) snprintf(a, sizeof(a), " %s ", l->s[i]); else snprintf(a, sizeof(a), "%s", l->s[i]);
        int nb = bk_atualizar(a, b, sizeof(b));
        motor_original_atualizar(a);
        if (nb < 0 || strcmp(a, b) != 0) {
            if (dif == 0) printf("  1a diferenca em %s, entrada %ld:\n    entrada: %s\n    motor:   %s\n    kernel:  %s\n", nome, i, l->s[i], a, nb < 0 ? "(erro)" : b);
            dif++;
        }
    }
    printf("%-34s %6ld entradas, %ld diferencas\n", nome, l->n, dif);
    return dif;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: comparar <pasta textos>\n"); return 2; }
    Lista A = {0}, B = {0}, C = {0}, D = {0}, E = {0}, F = {0};
    static char linha[MAXL], limpo[MAXL];
    long total_dif = 0, dif_g = 0, g_n = 0;

    for (int l = 0; l < bk_total_livros(); l++)
        for (int c = 1; c <= bk_livro_capitulos(l); c++) {
            char rel[64], cam[1024]; size_t n = 0; char *md = NULL;
            for (int t = 0; t < 2 && !md; t++) { bk_caminho_capitulo(l, c, t, rel, sizeof rel); snprintf(cam, sizeof cam, "%s/%s", argv[1], rel); md = ler_arquivo(cam, &n); }
            if (!md) { printf("FALTA %s %d\n", bk_livro_pasta(l), c); return 1; }
            char *p = md;
            while (*p) {
                char *fim = strchr(p, '\n'); size_t k = fim ? (size_t)(fim - p + 1) : strlen(p);
                if (k >= MAXL) k = MAXL - 1;
                memcpy(linha, p, k); linha[k] = 0; p += fim ? (size_t)(fim - p + 1) : strlen(p);
                if (strncmp(linha, "---", 3) == 0) break;
                if (linha[0] == '#' || linha[0] == '[') continue;
                int idx = 0; while (linha[idx] == '*' || linha[idx] == ' ') idx++;
                if (linha[idx] >= '1' && linha[idx] <= '9') {
                    int v = 0; while (linha[idx] >= '0' && linha[idx] <= '9' && v < 19) { idx++; v++; }
                    while (linha[idx] == '*' || linha[idx] == ' ') idx++;
                } else if (!(strncmp(linha, "**", 2) == 0 && linha[idx] && linha[idx] != '\n')) continue;

                /* G: a API bk_verso × limpar + atualizar do motor */
                {
                    static char gk[MAXL];
                    int r = bk_verso(&linha[idx], gk, sizeof gk);
                    motor_original_limpar(&linha[idx], limpo);
                    motor_original_atualizar(limpo);
                    g_n++;
                    if (r < 0 || strcmp(gk, limpo)) {
                        if (!dif_g) printf("  1a diferenca em G: %s %d\n    motor:  %s\n    kernel: %s\n", bk_livro_pasta(l), c, limpo, gk);
                        dif_g++;
                    }
                }
                motor_original_limpar(&linha[idx], limpo);
                for (char *q = limpo; *q; q++) if (*q == '\t') *q = ' ';
                lista_add(&A, limpo);
                juntar_palavras(limpo, &B);
                char tmp[MAXL]; size_t z = strlen(limpo);
                for (size_t i = 0; i <= z; i++) tmp[i] = (char)(((unsigned char)limpo[i] < 0x80) ? toupper((unsigned char)limpo[i]) : limpo[i]);
                lista_add(&C, tmp);
                int ini = 1;
                for (size_t i = 0; i <= z; i++) {
                    unsigned char ch = (unsigned char)limpo[i];
                    tmp[i] = (char)((ini && ch < 0x80 && islower(ch)) ? toupper(ch) : ch);
                    ini = ch == ' ' || ch == '(' || ch == '"';
                }
                lista_add(&D, tmp);
                size_t r = strlen(&linha[idx]); memcpy(tmp, &linha[idx], r + 1);
                while (r > 0 && (tmp[r - 1] == '\n' || tmp[r - 1] == '\r')) tmp[--r] = 0;
                lista_add(&E, tmp);
            }
            free(md);
        }

    /* F: textos longos. Junta versos seguidos até chegar perto de MAX_LINHA, em vários
       tamanhos-limite, para as trocas que crescem o texto não caberem (o motor deixa igual). */
    {
        static const int limites[] = {4000, 8000, 8150, 8180, 8185, 8188, 8189, 8190, 8191};
        for (int li = 0; li < (int)(sizeof limites / sizeof limites[0]); li++)
            for (long s = 0; s < A.n; s += 97) {
                static char t[MAXL]; size_t k = 0;
                for (long j = s; j < A.n && k < (size_t)limites[li]; j++) {
                    const char *v = A.s[j]; size_t m = strlen(v);
                    for (size_t q = 0; q < m && k < (size_t)limites[li]; q++) t[k++] = v[q];
                    if (k < (size_t)limites[li]) t[k++] = ' ';
                }
                t[k] = 0;
                lista_add(&F, t);
            }
    }

    printf("motor x kernel (API %d, regras %s)\n", bk_api_versao(), bk_regras_versao());
    total_dif += comparar("A versos limpos", &A, 0);
    total_dif += comparar("B palavras unicas", &B, 1);
    total_dif += comparar("C versos em maiusculas", &C, 0);
    total_dif += comparar("D iniciais maiusculas", &D, 0);
    total_dif += comparar("E linhas cruas do .md", &E, 0);
    total_dif += comparar("F textos longos (ate 8191 bytes)", &F, 0);
    printf("%-34s %6ld entradas, %ld diferencas\n", "G bk_verso x limpar+atualizar", g_n, dif_g);
    total_dif += dif_g;

    /* tempo: melhor de 3, só a atualização (conjunto A e B) */
    static char buf[MAXL], out[MAXL];
    double melhor[2][2] = {{1e9, 1e9}, {1e9, 1e9}};
    for (int rodada = 0; rodada < 3; rodada++)
        for (int conj = 0; conj < 2; conj++) {
            const Lista *L = conj == 0 ? &A : &B;
            double t0 = agora();
            for (long i = 0; i < L->n; i++) { if (conj) snprintf(buf, sizeof buf, " %s ", L->s[i]); else snprintf(buf, sizeof buf, "%s", L->s[i]); motor_original_atualizar(buf); }
            double t1 = agora();
            for (long i = 0; i < L->n; i++) { if (conj) snprintf(buf, sizeof buf, " %s ", L->s[i]); else snprintf(buf, sizeof buf, "%s", L->s[i]); bk_atualizar(buf, out, sizeof out); }
            double t2 = agora();
            if (t1 - t0 < melhor[conj][0]) melhor[conj][0] = t1 - t0;
            if (t2 - t1 < melhor[conj][1]) melhor[conj][1] = t2 - t1;
        }
    printf("tempo (melhor de 3), so a atualizacao de ortografia:\n");
    printf("  A %ld versos:   motor %.3f s (%.1f us/verso)   kernel %.3f s (%.1f us/verso)   %.1fx\n", A.n,
           melhor[0][0], melhor[0][0] * 1e6 / A.n, melhor[0][1], melhor[0][1] * 1e6 / A.n, melhor[0][0] / melhor[0][1]);
    printf("  B %ld palavras: motor %.3f s (%.1f us/palavra) kernel %.3f s (%.1f us/palavra) %.1fx\n", B.n,
           melhor[1][0], melhor[1][0] * 1e6 / B.n, melhor[1][1], melhor[1][1] * 1e6 / B.n, melhor[1][0] / melhor[1][1]);

    printf("RESULTADO: %s (%ld diferencas)\n", total_dif ? "FALHOU" : "IGUAL", total_dif);
    Lista *todas[] = {&A, &B, &C, &D, &E, &F};
    for (int q = 0; q < 6; q++) { for (long i = 0; i < todas[q]->n; i++) free(todas[q]->s[i]); free(todas[q]->s); }
    return total_dif != 0;
}
