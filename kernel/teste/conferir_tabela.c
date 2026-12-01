/* =============================================================================
 * conferir_tabela.c — confere a tabela gerada contra as chamadas REAIS do motor.
 *
 * O que faz: roda atualizar_ortografia() de uma cópia do motor em que cada chamada
 *            de regra (substituir_*, sufixos, gerúndio) DENTRO de atualizar_ortografia
 *            foi trocada por um registro (TR_*) que anota tipo, antigo e novo e depois
 *            chama a função de verdade. Todas as regras do motor rodam em toda chamada
 *            (nenhuma depende do texto), então uma chamada dá a lista completa.
 *            Depois compara essa lista, item por item, com a tabela do kernel
 *            (gerado/regras_tabela.inc) e com o flag de acento calculado pelo gerador.
 * Por quê:   prova que o gerador abriu todos os laços e tabelas do motor (partes 1 a 12,
 *            mesóclise, -has) na mesma ordem e com os mesmos bytes, inclusive regras
 *            que nenhum versículo de hoje usa (o teste da Bíblia não pegaria essas).
 * Como rodar: teste/conferir_tabela.ps1 (cria a cópia com TR_* em trabalho/ e compila).
 * Data:      27/11/2026. Fonte: motor.biblia.c (commit 15ef5f8), sem mudar o original.
 * ============================================================================= */
#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* ---- lado do motor: os registros TR_* que a cópia do motor chama ---- */
typedef struct { int tipo; const char *a, *n; } Chamada;
static Chamada chamadas[100000];
static int nchamadas;

void substituir_texto(char *str, const char *antigo, const char *novo);
void substituir_inicio_palavra(char *str, const char *antigo, const char *novo);
void substituir_palavra_inteira(char *str, const char *antigo, const char *novo);
void atualizar_sufixos_e_enclises(char *str);
void converter_infinitivo_lusitano_para_gerundio(char *texto);

static char *guardar(const char *s) {          /* os buffers ant/nov do motor mudam: copiar */
    static char area[4 << 20]; static size_t usado;
    size_t n = strlen(s) + 1;
    if (usado + n > sizeof(area)) return "(sem espaco)";
    memcpy(area + usado, s, n); usado += n;
    return area + usado - n;
}
static void anotar(int tipo, const char *a, const char *n) {
    if (nchamadas < 100000) { chamadas[nchamadas].tipo = tipo; chamadas[nchamadas].a = guardar(a); chamadas[nchamadas].n = guardar(n); }
    nchamadas++;
}
void TR_T(char *t, const char *a, const char *n) { anotar(0, a, n); substituir_texto(t, a, n); }
void TR_I(char *t, const char *a, const char *n) { anotar(1, a, n); substituir_inicio_palavra(t, a, n); }
void TR_W(char *t, const char *a, const char *n) { anotar(2, a, n); substituir_palavra_inteira(t, a, n); }
void TR_S(char *t) { anotar(3, "", ""); atualizar_sufixos_e_enclises(t); }
void TR_G(char *t) { anotar(4, "", ""); converter_infinitivo_lusitano_para_gerundio(t); }

/* ---- lado do kernel: a tabela gerada ---- */
typedef struct { int tipo, acento; const char *a, *n; unsigned la, ln; } Item;
#define R(t, a, n, ac) { t, ac, a, n, sizeof(a) - 1, sizeof(n) - 1 },
enum { R_TEXTO, R_INICIO, R_INTEIRA, R_SUFIXOS, R_GERUNDIO };
static const Item TABELA[] = {
#include "../gerado/regras_tabela.inc"
};
#undef R
#define TOTAL ((int)(sizeof(TABELA) / sizeof(TABELA[0])))

void atualizar_ortografia(char *texto);

/* mesma conta de substituir_inicio_palavra() no motor, feita aqui de novo */
static int acento_do_motor(const char *antigo, const char *novo) {
    size_t ta = strlen(antigo), tn = strlen(novo);
    int x = 0, y = 0;
    for (size_t k = 0; k < ta; k++) if ((unsigned char)antigo[k] >= 0x80) x++;
    for (size_t k = 0; k < tn; k++) if ((unsigned char)novo[k] >= 0x80) y++;
    int ac = y > x;
    if (strchr(antigo, 'h') != NULL && strchr(novo, 'h') == NULL) ac = 0;
    if (ta > 0 && (unsigned char)antigo[ta - 1] < 0x80 && !isalpha((unsigned char)antigo[ta - 1])) ac = 0;
    return ac;
}

int main(void) {
    static char texto[8192] = "No principio creou Deus os céus e a terra.";
    atualizar_ortografia(texto);

    /* o motor ignora regra com "antigo" vazio; a tabela não tem essas */
    int k = 0, dif = 0, vazias = 0;
    for (int i = 0; i < nchamadas && i < 100000; i++) {
        const Chamada *c = &chamadas[i];
        if (c->tipo < 3 && c->a[0] == '\0') { vazias++; continue; }
        if (k >= TOTAL) { printf("motor tem regra a mais: %d '%s' -> '%s'\n", c->tipo, c->a, c->n); dif++; break; }
        const Item *t = &TABELA[k];
        int ac = c->tipo == 1 ? acento_do_motor(c->a, c->n) : 0;
        if (t->tipo != c->tipo || strcmp(t->a, c->a) || strcmp(t->n, c->n) || t->la != strlen(c->a) || t->ln != strlen(c->n) || t->acento != ac) {
            if (dif < 10) printf("diferente na regra %d: motor (%d '%s' -> '%s' acento %d)  tabela (%d '%s' -> '%s' acento %d)\n",
                                 k, c->tipo, c->a, c->n, ac, t->tipo, t->a, t->n, t->acento);
            dif++;
        }
        k++;
    }
    if (k != TOTAL) { printf("quantidade diferente: motor %d, tabela %d\n", k, TOTAL); dif++; }
    printf("chamadas no motor: %d (vazias: %d)  regras na tabela: %d  diferencas: %d\n", nchamadas, vazias, TOTAL, dif);
    printf("RESULTADO: %s\n", dif ? "FALHOU" : "PASSOU (tabela = chamadas do motor, mesma ordem e mesmos bytes)");
    return dif != 0;
}
