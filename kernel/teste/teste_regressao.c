/* =============================================================================
 * teste_regressao.c â€” teste automÃ¡tico: os 31104 itens da BÃ­blia tÃªm de sair IGUAIS
 *                     ao golden, byte a byte.
 *
 * O que faz: usa sÃ³ a API bk_* â€” lÃª os 1189 capÃ­tulos, chama bk_capitulo, monta
 *            "ref<TAB>texto\n" (LF) para cada verso e subtÃ­tulo e compara com o golden
 *            por SHA-256 e linha a linha. Se diferir, mostra o PRIMEIRO versÃ­culo
 *            diferente (e mais atÃ© 19) e sai com cÃ³digo 1.
 * Por quÃª:   toda mudanÃ§a no kernel ou nas regras tem de provar que nÃ£o mudou nenhum
 *            versÃ­culo sem querer. O mesmo teste roda com o kernel novo e com o motor
 *            original (biblia_kernel.c com -DBK_USAR_MOTOR_ORIGINAL).
 * Data:      27/11/2026. Fonte: teste_regressao.c do protÃ³tipo (biblia-build/kernel_rev),
 *            agora com o golden do motor atual (commit 15ef5f8).
 *
 * Compilar (dentro de kernel_v1; veja rodar_testes.ps1 / rodar_testes.sh):
 *   kernel:  gcc -O2 -I. teste/teste_regressao.c biblia_kernel.c -o teste/teste_regressao.exe
 *   motor:   gcc -O2 -w -I. -I<pasta do motor> -DBK_USAR_MOTOR_ORIGINAL teste/teste_regressao.c biblia_kernel.c -o teste/teste_regressao_motor.exe
 *   (Linux/macOS: acrescente -lpthread)
 *
 * Rodar:
 *   teste_regressao <pasta textos> <golden.tsv>                -> confere (0 = passou, 1 = falhou)
 *   teste_regressao <pasta textos> <golden.tsv> --threads 8    -> idem + 8 threads ao mesmo tempo
 *   teste_regressao <pasta textos> <golden.tsv> --atualizar    -> regrava o golden e o .sha256
 *                                                                 (sÃ³ quando a mudanÃ§a Ã© de propÃ³sito)
 * Confere:
 *   1. SHA-256 da saÃ­da == bk_golden_sha256() (o valor compilado no kernel)
 *   2. SHA-256 da saÃ­da == SHA-256 do arquivo golden e do .sha256 ao lado
 *   3. --threads N: N threads ao mesmo tempo dÃ£o o mesmo SHA (kernel reentrante)
 * Formato do golden: "ref<TAB>texto\n" (LF), ref = "01-GEN 1:1" ou "01-GEN 1:subtitulo".
 * ============================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "biblia_kernel.h"
#include "sha256.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct { char *d; size_t n, cap; } Buf;
static void buf_add(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->d = (char *)realloc(b->d, b->cap);
        if (!b->d) { fprintf(stderr, "sem memoria\n"); exit(2); }
    }
    memcpy(b->d + b->n, s, n); b->n += n; b->d[b->n] = '\0';
}

static char *ler_arquivo(const char *caminho, size_t *n) {
    FILE *f = fopen(caminho, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long t = ftell(f); fseek(f, 0, SEEK_SET);
    char *d = (char *)malloc((size_t)t + 1);
    if (!d) { fclose(f); return NULL; }
    *n = fread(d, 1, (size_t)t, f); d[*n] = '\0';
    fclose(f);
    return d;
}

typedef struct { Buf *saida; const char *pasta; int capitulo; long *itens; } Ctx;
static int ao_item(void *p, int tipo, int numero, const char *texto, size_t n) {
    Ctx *c = (Ctx *)p;
    char ref[64];
    int k = tipo == BK_VERSO ? snprintf(ref, sizeof(ref), "%s %d:%d\t", c->pasta, c->capitulo, numero)
                             : snprintf(ref, sizeof(ref), "%s %d:subtitulo\t", c->pasta, c->capitulo);
    buf_add(c->saida, ref, (size_t)k);
    /* tab dentro do texto vira espaÃ§o, como em varredura.c (hoje nenhum .md tem tab) */
    for (size_t i = 0; i < n; i++) buf_add(c->saida, texto[i] == '\t' ? " " : texto + i, 1);
    buf_add(c->saida, "\n", 1);
    (*c->itens)++;
    return 0;
}

/* BÃ­blia inteira -> texto do golden. Devolve 0 se faltou arquivo. */
static int gerar(const char *raiz, Buf *saida, long *itens, long *capitulos) {
    *itens = 0; *capitulos = 0;
    for (int l = 0; l < bk_total_livros(); l++) {
        for (int c = 1; c <= bk_livro_capitulos(l); c++) {
            char rel[64], caminho[1024]; size_t n = 0; char *md = NULL;
            for (int t = 0; t < 2 && !md; t++) {
                bk_caminho_capitulo(l, c, t, rel, sizeof(rel));
                snprintf(caminho, sizeof(caminho), "%s/%s", raiz, rel);
                md = ler_arquivo(caminho, &n);
            }
            if (!md) { fprintf(stderr, "FALTA: %s cap %d\n", bk_livro_pasta(l), c); return 0; }
            Ctx ctx = { saida, bk_livro_pasta(l), c, itens };
            int r = bk_capitulo(md, n, ao_item, &ctx);
            free(md);
            if (r < 0) { fprintf(stderr, "erro %d em %s %d\n", r, bk_livro_pasta(l), c); return 0; }
            (*capitulos)++;
        }
    }
    return 1;
}

static void sha_de(const char *d, size_t n, char hex[65]) {
    Sha256 s; sha256_ini(&s); sha256_add(&s, d, n); sha256_fim(&s, hex);
}

/* mostra o 1Âº versÃ­culo diferente (e mais atÃ© 19) entre o golden e a saÃ­da */
static long listar_diferencas(const char *esperado, const char *obtido) {
    long dif = 0, linhas = 0;
    const char *a = esperado, *b = obtido;
    while (*a || *b) {
        const char *fa = strchr(a, '\n'), *fb = strchr(b, '\n');
        size_t la = fa ? (size_t)(fa - a) : strlen(a), lb = fb ? (size_t)(fb - b) : strlen(b);
        linhas++;
        if (la != lb || memcmp(a, b, la) != 0) {
            if (dif == 0) printf("PRIMEIRO VERSICULO DIFERENTE (linha %ld do golden):\n", linhas);
            if (dif < 20) printf("  linha %ld\n    golden: %.*s\n    agora:  %.*s\n", linhas, (int)la, a, (int)lb, b);
            dif++;
        }
        a = fa ? fa + 1 : a + la;
        b = fb ? fb + 1 : b + lb;
    }
    return dif;
}

/* ---- threads ---- */
typedef struct { const char *raiz; char hex[65]; } Trab;
#ifdef _WIN32
static DWORD WINAPI trabalho(LPVOID p)
#else
static void *trabalho(void *p)
#endif
{
    Trab *t = (Trab *)p; Buf b = {0}; long i, c;
    if (gerar(t->raiz, &b, &i, &c)) sha_de(b.d, b.n, t->hex); else strcpy(t->hex, "FALHOU");
    free(b.d);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "uso: teste_regressao <textos> <golden.tsv> [--atualizar | --threads N]\n"); return 2; }
    const char *raiz = argv[1], *golden = argv[2];
    int atualizar = argc > 3 && !strcmp(argv[3], "--atualizar");
    int threads = argc > 4 && !strcmp(argv[3], "--threads") ? atoi(argv[4]) : 0;

    if (!BK_API_COMPATIVEL()) { printf("FALHOU: API %d, esperado %d.x\n", bk_api_versao(), BK_API_MAIOR); return 1; }
#ifdef BK_USAR_MOTOR_ORIGINAL
    printf("motor ORIGINAL (motor.biblia.c) pela API do kernel %d, regras %s\n", bk_api_versao(), bk_regras_versao());
#else
    printf("kernel API %d, regras %s\n", bk_api_versao(), bk_regras_versao());
#endif

    Buf saida = {0}; long itens, caps;
    if (!gerar(raiz, &saida, &itens, &caps)) return 1;
    char hex[65]; sha_de(saida.d, saida.n, hex);
    printf("capitulos=%ld itens=%ld bytes=%zu sha256=%s\n", caps, itens, saida.n, hex);

    char caminho_sha[1024]; snprintf(caminho_sha, sizeof(caminho_sha), "%s.sha256", golden);
    if (atualizar) {
        FILE *f = fopen(golden, "wb"); if (!f) { printf("nao consegui gravar %s\n", golden); return 1; }
        fwrite(saida.d, 1, saida.n, f); fclose(f);
        f = fopen(caminho_sha, "wb"); if (!f) { printf("nao consegui gravar %s\n", caminho_sha); return 1; }
        fprintf(f, "%s  todos_versos.golden.tsv\n", hex); fclose(f);
        printf("golden regravado. Ponha este SHA em BK_GOLDEN_SHA256 (biblia_kernel.c) e revise o 'git diff' do golden.\n");
        return 0;
    }

    int falhou = 0;
    size_t ng = 0; char *g = ler_arquivo(golden, &ng);
    if (!g) { printf("FALHOU: nao achei o golden %s\n", golden); return 1; }
    char hex_g[65]; sha_de(g, ng, hex_g);
    if (strcmp(hex, hex_g) != 0) {
        long d = listar_diferencas(g, saida.d);
        printf("FALHOU: %ld linha(s) diferente(s) do golden\n", d);
        falhou = 1;
    }
    if (strcmp(hex, bk_golden_sha256()) != 0) { printf("FALHOU: sha da saida != bk_golden_sha256() (%s)\n", bk_golden_sha256()); falhou = 1; }
    if (strcmp(hex_g, bk_golden_sha256()) != 0) { printf("FALHOU: o arquivo golden (%s) nao bate com bk_golden_sha256()\n", hex_g); falhou = 1; }
    size_t ns = 0; char *s = ler_arquivo(caminho_sha, &ns);
    if (!s) { printf("FALHOU: nao achei %s\n", caminho_sha); falhou = 1; }
    else if (ns < 64 || strncmp(s, hex_g, 64) != 0) { printf("FALHOU: %s nao bate com o golden\n", caminho_sha); falhou = 1; }

    if (threads > 0) {
        if (threads > 64) threads = 64;
        Trab t[64];
#ifdef _WIN32
        HANDLE h[64];
        for (int i = 0; i < threads; i++) { t[i].raiz = raiz; h[i] = CreateThread(NULL, 1 << 20, trabalho, &t[i], 0, NULL); }
        WaitForMultipleObjects((DWORD)threads, h, TRUE, INFINITE);
#else
        pthread_t h[64];
        for (int i = 0; i < threads; i++) { t[i].raiz = raiz; pthread_create(&h[i], NULL, trabalho, &t[i]); }
        for (int i = 0; i < threads; i++) pthread_join(h[i], NULL);
#endif
        int iguais = 0;
        for (int i = 0; i < threads; i++) iguais += strcmp(t[i].hex, hex) == 0;
        printf("threads: %d de %d deram o mesmo SHA-256\n", iguais, threads);
        if (iguais != threads) falhou = 1;
    }

    free(saida.d); free(g); free(s);
    if (falhou) printf("RESULTADO: FALHOU\n");
    else printf("RESULTADO: PASSOU (%ld itens iguais ao golden)\n", itens);
    return falhou;
}
