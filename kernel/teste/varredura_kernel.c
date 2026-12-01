/* =============================================================================
 * varredura_kernel.c — a mesma varredura de biblia-build/varredura.c, com o KERNEL.
 *
 * O que faz: lê os 1189 capítulos, limpa e atualiza cada verso e subtítulo e grava, na
 *            pasta atual, os mesmos 4 arquivos de varredura.c, no mesmo formato e ordem:
 *              todos_versos.tsv  ref <TAB> texto atualizado          (todo verso)
 *              versos.tsv        ref <TAB> original <TAB> atualizado (verso que mudou)
 *              palavras.tsv      original <TAB> atualizada <TAB> vezes <TAB> 1ª ref
 *                                (cada uma das palavras únicas, atualizada sozinha)
 *              resumo.txt        totais
 * Por quê:   se os 4 arquivos saem byte a byte iguais aos de varredura.c (que usa o
 *            motor.biblia.c original), o kernel dá o mesmo texto nos 31104 versos e nas
 *            31025 palavras únicas. Também serve para medir o tempo antes/depois.
 * Diferença: só a origem das funções. Aqui biblia_kernel.c é incluído direto (para usar
 *            limpar_texto_verso e bk_atualizar_no_lugar, que são static no kernel), e o
 *            caminho do capítulo vem de bk_caminho_capitulo (o motor faz o mesmo em
 *            abrir_arquivo_capitulo, que é da parte 4 e não entra no kernel).
 * Uso:       varredura_kernel <pasta textos>      (grava na pasta atual)
 * Data:      27/11/2026. Fonte: biblia-build/varredura.c (26/11/2026).
 * ============================================================================= */
#include "../biblia_kernel.c"
#include <stdlib.h>
#include <time.h>

#define CAP_HASH 524288

typedef struct {
    char *orig;
    char *novo;
    int vezes;
    char ref[32];
} Entrada;

static Entrada tabela[CAP_HASH];
static int total_unicas = 0;

static unsigned long hash_str(const char *s) {
    unsigned long h = 2166136261UL;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619UL; }
    return h;
}

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static int eh_sep(unsigned char c) {
    return c == ' ' || c == ',' || c == '.' || c == ';' || c == ':' || c == '!' ||
           c == '?' || c == '(' || c == ')' || c == '"' || c == '\t' || c == '\0';
}

static void registrar_palavra(const char *palavra, const char *ref) {
    unsigned long i = hash_str(palavra) & (CAP_HASH - 1);
    while (tabela[i].orig != NULL) {
        if (strcmp(tabela[i].orig, palavra) == 0) { tabela[i].vezes++; return; }
        i = (i + 1) & (CAP_HASH - 1);
    }
    if (total_unicas >= CAP_HASH - 1) return;

    char buf[MAX_LINHA];
    snprintf(buf, sizeof(buf), " %s ", palavra);
    bk_atualizar_no_lugar(buf);
    /* tira os espacos das pontas */
    char *ini = buf; while (*ini == ' ') ini++;
    size_t n = strlen(ini); while (n > 0 && ini[n - 1] == ' ') ini[--n] = '\0';

    tabela[i].orig = dup_str(palavra);
    tabela[i].novo = dup_str(ini);
    tabela[i].vezes = 1;
    snprintf(tabela[i].ref, sizeof(tabela[i].ref), "%s", ref);
    total_unicas++;
}

static void quebrar_palavras(const char *texto, const char *ref) {
    char palavra[256];
    int p = 0;
    for (int i = 0;; i++) {
        unsigned char c = (unsigned char)texto[i];
        if (eh_sep(c)) {
            if (p > 0) { palavra[p] = '\0'; registrar_palavra(palavra, ref); p = 0; }
            if (c == '\0') break;
        } else if (p < 250) {
            palavra[p++] = (char)c;
        }
    }
}

static void tirar_tab(char *s) { for (; *s; s++) if (*s == '\t') *s = ' '; }

/* mesma busca de abrir_arquivo_capitulo() do motor: "%02d.md", depois "%03d.md" */
static FILE *abrir_capitulo(const char *raiz, int livro, int c) {
    char rel[64], caminho[600];
    for (int t = 0; t < 2; t++) {
        if (bk_caminho_capitulo(livro, c, t, rel, sizeof(rel)) < 0) return NULL;
        snprintf(caminho, sizeof(caminho), "%s/%s", raiz, rel);
        FILE *f = fopen(caminho, "r");
        if (f) return f;
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: varredura_kernel <pasta textos>\n"); return 2; }
    const char *raiz = argv[1];
    clock_t t0 = clock();
    FILE *fv = fopen("versos.tsv", "w");
    FILE *fp = fopen("palavras.tsv", "w");
    FILE *fr = fopen("resumo.txt", "w");
    FILE *ft = fopen("todos_versos.tsv", "w");  /* todo verso, já atualizado pelo kernel */
    if (!fv || !fp || !fr || !ft) { printf("Erro ao criar arquivos de saida.\n"); return 1; }

    long caps = 0, caps_faltando = 0, versos = 0, versos_mudados = 0;

    for (int t = 0; t < 2; t++) {
        int qtd = t == 0 ? 39 : 27;
        for (int b = 0; b < qtd; b++) {
            int livro = t == 0 ? b : 39 + b;
            const char *pasta = bk_livro_pasta(livro);
            int ncap = bk_livro_capitulos(livro);

            for (int c = 1; c <= ncap; c++) {
                FILE *f = abrir_capitulo(raiz, livro, c);
                if (!f) { caps_faltando++; fprintf(fr, "FALTA: %s cap %d\n", pasta, c); continue; }
                caps++;

                char linha[MAX_LINHA], limpo[MAX_LINHA], novo[MAX_LINHA];
                while (fgets(linha, sizeof(linha), f)) {
                    if (strncmp(linha, "---", 3) == 0) break;
                    if (linha[0] == '#' || linha[0] == '[') continue;

                    int idx = 0;
                    while (linha[idx] == '*' || linha[idx] == ' ') idx++;

                    char ref[32];
                    if (linha[idx] >= '1' && linha[idx] <= '9') {
                        char num[20]; int v = 0;
                        while (linha[idx] >= '0' && linha[idx] <= '9' && v < 19) num[v++] = linha[idx++];
                        num[v] = '\0';
                        while (linha[idx] == '*' || linha[idx] == ' ') idx++;
                        snprintf(ref, sizeof(ref), "%s %d:%s", pasta, c, num);
                    } else if (strncmp(linha, "**", 2) == 0 && linha[idx] != '\0' && linha[idx] != '\n') {
                        snprintf(ref, sizeof(ref), "%s %d:subtitulo", pasta, c);
                    } else {
                        continue;
                    }

                    limpar_texto_verso(&linha[idx], limpo);
                    tirar_tab(limpo);
                    strcpy(novo, limpo);
                    bk_atualizar_no_lugar(novo);
                    versos++;
                    fprintf(ft, "%s\t%s\n", ref, novo);
                    if (strcmp(limpo, novo) != 0) {
                        versos_mudados++;
                        fprintf(fv, "%s\t%s\t%s\n", ref, limpo, novo);
                    }
                    quebrar_palavras(limpo, ref);
                }
                fclose(f);
            }
        }
    }

    long palavras_mudadas = 0;
    for (int i = 0; i < CAP_HASH; i++) {
        if (tabela[i].orig && strcmp(tabela[i].orig, tabela[i].novo) != 0) {
            palavras_mudadas++;
            fprintf(fp, "%s\t%s\t%d\t%s\n", tabela[i].orig, tabela[i].novo, tabela[i].vezes, tabela[i].ref);
        }
    }

    fprintf(fr, "capitulos_lidos=%ld\ncapitulos_faltando=%ld\nversos=%ld\nversos_mudados=%ld\n"
                "palavras_unicas=%d\npalavras_unicas_mudadas=%ld\n",
            caps, caps_faltando, versos, versos_mudados, total_unicas, palavras_mudadas);
    fclose(fv); fclose(fp); fclose(fr); fclose(ft);
    printf("Pronto: %ld capitulos, %ld versos, %ld versos mudados, %d palavras unicas (%.2f s de CPU).\n",
           caps, versos, versos_mudados, total_unicas, (double)(clock() - t0) / CLOCKS_PER_SEC);
    for (int i = 0; i < CAP_HASH; i++) { free(tabela[i].orig); free(tabela[i].novo); }
    return 0;
}
