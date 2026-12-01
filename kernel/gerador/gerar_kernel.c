/* =============================================================================
 * gerar_kernel.c — GERADOR das partes do kernel que vêm do motor.biblia.c
 *
 * O que faz:
 *   Lê o motor.biblia.c (sem mudar nada nele) e escreve 3 arquivos em gerado/:
 *     motor_secoes.inc  — as partes 1 (tabelas de livros) e 3 (limpeza, gerúndio,
 *                         sufixos/ênclises) copiadas do motor como estão, com
 *                         "static" na frente, SEM as funções substituir_* e
 *                         atualizar_ortografia (que no kernel viram a tabela);
 *     regras_tabela.inc — TODAS as regras de atualizar_ortografia(), na MESMA ordem,
 *                         uma linha R(tipo, "antigo", "novo", acento) por regra, com
 *                         os comentários do motor (partes 1 a 12) no mesmo lugar;
 *     regras_indice.inc — índice das regras pelo 1º par de bytes (bigrama) do "antigo",
 *                         para o kernel visitar só as regras que podem casar.
 *
 * Por quê:
 *   As regras continuam sendo escritas no motor, do jeito de sempre. Depois de mudar
 *   uma regra, basta rodar este gerador de novo: o kernel passa a ter a regra nova,
 *   na mesma posição, sem ninguém copiar nada à mão.
 *
 * Como lê atualizar_ortografia():
 *   É um interpretador pequeno do C que o motor usa ali: blocos { }, tabelas
 *   "static const char *X[] / X[][2] / struct {...} X[]", "int n = (int)(sizeof...)",
 *   "char a[16], b[16];", laços for (int i = ...; i < ...; i++), if/else,
 *   snprintf(buf, sizeof(buf), "%s...", ...), e as chamadas
 *   substituir_texto / substituir_inicio_palavra / substituir_palavra_inteira (texto, a, b),
 *   atualizar_sufixos_e_enclises(texto) e converter_infinitivo_lusitano_para_gerundio(texto).
 *   O laço roda aqui, na hora de gerar, e cada chamada vira uma linha da tabela.
 *   QUALQUER outra instrução faz o gerador PARAR com erro e o número da linha: assim
 *   nenhuma regra escrita de um jeito novo fica de fora sem ninguém ver.
 *
 * Proteções:
 *   - Regra com "antigo" vazio: o motor ignora (return); aqui ela não entra na tabela.
 *   - As funções substituir_* do motor ficam assinadas (FNV-1a de 64 bits do texto delas).
 *     O kernel tem a cópia rápida delas (bk_troca_* em biblia_kernel.c) e confere a
 *     assinatura na compilação: se alguém mudar substituir_* no motor, o kernel não
 *     compila até alguém revisar a cópia rápida e atualizar o valor esperado.
 *   - Nas partes copiadas, o gerador para com erro se achar printf, system, arquivo,
 *     teclado, malloc ou variável "static" que muda (o kernel tem de ser reentrante).
 *
 * Compilar e rodar (Windows, PowerShell, dentro de kernel_v1):
 *   gcc -O2 -Wall -Wextra gerador/gerar_kernel.c -o gerador/gerar_kernel.exe
 *   gerador/gerar_kernel.exe <caminho>/motor/motor.biblia.c gerado
 *   (Linux/macOS: o mesmo, sem ".exe")
 *
 * Data: 27/11/2026. Fonte: motor.biblia.c do app Windows (WebView2), commit 15ef5f8,
 *       e o protótipo gen_regras.c de biblia-build/kernel_rev (que só conhecia as
 *       formas de regra antigas e não lia as partes 10, 11 e 12 novas).
 * ============================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include "../teste/sha256.h"

/* -----------------------------------------------------------------------------
 * 1. ARQUIVO E ERROS
 * ----------------------------------------------------------------------------- */
static void morrer(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "gerar_kernel: ERRO: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(2);
}

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) morrer("sem memoria"); return p; }
static void *xrealloc(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) morrer("sem memoria"); return p; }
static char *xstrndup(const char *s, size_t n) { char *d = xmalloc(n + 1); memcpy(d, s, n); d[n] = 0; return d; }

static char *ler_tudo(const char *caminho, size_t *n) {
    FILE *f = fopen(caminho, "rb");
    if (!f) morrer("nao consegui abrir %s", caminho);
    fseek(f, 0, SEEK_END); long t = ftell(f); fseek(f, 0, SEEK_SET);
    if (t < 0) morrer("nao consegui medir %s", caminho);
    char *d = xmalloc((size_t)t + 1);
    *n = fread(d, 1, (size_t)t, f); d[*n] = 0;
    fclose(f);
    return d;
}

static FILE *criar(const char *pasta, const char *nome) {
    char c[1024]; snprintf(c, sizeof(c), "%s/%s", pasta, nome);
    FILE *f = fopen(c, "wb");
    if (!f) morrer("nao consegui criar %s", c);
    return f;
}

/* -----------------------------------------------------------------------------
 * 2. TOKENS DO CORPO DE atualizar_ortografia()
 *    Os comentários ficam numa lista à parte (com a linha), para voltarem à tabela.
 * ----------------------------------------------------------------------------- */
enum { T_ID, T_STR, T_NUM, T_CHR, T_PUN, T_FIM };
typedef struct { int tipo; char *txt; int linha; } Tok;
static Tok *tk; static int ntk, captk;
typedef struct { char *txt; int linha; } Coment;
static Coment *com; static int ncom, capcom, com_saiu;

static void novo_tok(int tipo, const char *ini, size_t n, int linha) {
    if (ntk == captk) { captk = captk ? captk * 2 : 65536; tk = xrealloc(tk, (size_t)captk * sizeof(Tok)); }
    tk[ntk].tipo = tipo; tk[ntk].txt = xstrndup(ini, n); tk[ntk].linha = linha; ntk++;
}
static void novo_com(const char *ini, size_t n, int linha) {
    if (ncom == capcom) { capcom = capcom ? capcom * 2 : 1024; com = xrealloc(com, (size_t)capcom * sizeof(Coment)); }
    com[ncom].txt = xstrndup(ini, n); com[ncom].linha = linha; ncom++;
}

static void tokenizar(const char *s, size_t ini, size_t fim, int linha) {
    static const char *duplos[] = {"++", "--", "<=", ">=", "==", "!=", "&&", "||", "->", "+=", "-=", NULL};
    size_t i = ini;
    while (i < fim) {
        char c = s[i];
        if (c == '\n') { linha++; i++; continue; }
        if (isspace((unsigned char)c)) { i++; continue; }
        if (c == '/' && s[i + 1] == '/') {
            size_t j = i; while (j < fim && s[j] != '\n') j++;
            novo_com(s + i, j - i, linha); i = j; continue;
        }
        if (c == '/' && s[i + 1] == '*') {
            size_t j = i + 2; int l0 = linha;
            while (j + 1 < fim && !(s[j] == '*' && s[j + 1] == '/')) { if (s[j] == '\n') linha++; j++; }
            if (j + 1 >= fim) morrer("comentario sem fim (linha %d)", l0);
            novo_com(s + i, j + 2 - i, l0); i = j + 2; continue;
        }
        if (c == '"' || c == '\'') {
            size_t j = i + 1;
            while (j < fim && s[j] != c) { if (s[j] == '\\') j++; if (s[j] == '\n') morrer("literal com quebra de linha (linha %d)", linha); j++; }
            novo_tok(c == '"' ? T_STR : T_CHR, s + i, j + 1 - i, linha);
            i = j + 1; continue;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            size_t j = i; while (j < fim && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            novo_tok(T_ID, s + i, j - i, linha); i = j; continue;
        }
        if (isdigit((unsigned char)c)) {
            size_t j = i; while (j < fim && (isalnum((unsigned char)s[j]))) j++;
            novo_tok(T_NUM, s + i, j - i, linha); i = j; continue;
        }
        int achou = 0;
        for (int d = 0; duplos[d]; d++)
            if (s[i] == duplos[d][0] && s[i + 1] == duplos[d][1]) { novo_tok(T_PUN, s + i, 2, linha); i += 2; achou = 1; break; }
        if (achou) continue;
        novo_tok(T_PUN, s + i, 1, linha); i++;
    }
    novo_tok(T_FIM, "", 0, linha);
}

/* decodifica UM literal C ("...") em bytes; devolve o tamanho */
static size_t decodificar(const char *lit, unsigned char *out, size_t cap) {
    size_t n = 0; const char *p = lit + 1;
    while (*p && *p != '"') {
        unsigned v;
        if (*p != '\\') v = (unsigned char)*p++;
        else {
            p++;
            if (*p == 'x') {
                p++; v = 0;
                if (!isxdigit((unsigned char)*p)) morrer("escape \\x sem digitos em %s", lit);
                while (isxdigit((unsigned char)*p)) { v = v * 16 + (unsigned)(isdigit((unsigned char)*p) ? *p - '0' : tolower((unsigned char)*p) - 'a' + 10); p++; }
            } else if (*p >= '0' && *p <= '7') {
                int k = 0; v = 0;
                while (k < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (unsigned)(*p - '0'); p++; k++; }
            } else {
                char e = *p++;
                switch (e) {
                case 'n': v = '\n'; break; case 't': v = '\t'; break; case 'r': v = '\r'; break;
                case 'a': v = '\a'; break; case 'b': v = '\b'; break; case 'f': v = '\f'; break;
                case 'v': v = '\v'; break; case '\\': case '"': case '\'': case '?': v = (unsigned char)e; break;
                default: morrer("escape desconhecido \\%c em %s", e, lit);
                }
            }
            if (v > 255) morrer("escape maior que 1 byte em %s", lit);
        }
        if (n + 1 >= cap) morrer("literal grande demais");
        out[n++] = (unsigned char)v;
    }
    out[n] = 0;
    return n;
}

/* -----------------------------------------------------------------------------
 * 3. VALORES DO INTERPRETADOR
 *    Texto guarda os bytes e, quando veio só de literais do motor, a grafia original
 *    (para a tabela mostrar a regra exatamente como está escrita no motor).
 * ----------------------------------------------------------------------------- */
enum { V_INT, V_STR, V_LISTA, V_STRUCT, V_BUF };
typedef struct Valor Valor;
struct Valor {
    int tipo;
    long n;                       /* V_INT                         */
    unsigned char *s; size_t ns;  /* V_STR e V_BUF (conteúdo)      */
    char *fonte;                  /* grafia no motor, ou NULL      */
    int linha;                    /* linha do motor de onde veio   */
    Valor **itens; int nitens;    /* V_LISTA e V_STRUCT            */
    char **campos;                /* nomes dos campos (V_STRUCT)   */
    long cap;                     /* V_BUF: tamanho de char x[cap] */
};

static Valor *v_novo(int tipo) { Valor *v = xmalloc(sizeof(Valor)); memset(v, 0, sizeof(*v)); v->tipo = tipo; return v; }
static Valor *v_int(long n) { Valor *v = v_novo(V_INT); v->n = n; return v; }
static Valor VAZIO_INT = { V_INT, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0 };

/* "sizeof" de mentira, mas coerente: sizeof(X) / sizeof(X[0]) dá o número de itens */
static long tam_de(const Valor *v) {
    switch (v->tipo) {
    case V_INT: return 4;
    case V_STR: return 8;          /* ponteiro const char* */
    case V_BUF: return v->cap;
    default: { long t = 0; for (int i = 0; i < v->nitens; i++) t += tam_de(v->itens[i]); return t; }
    }
}

/* -----------------------------------------------------------------------------
 * 4. ESCOPO (nomes de tabelas, contadores e buffers)
 * ----------------------------------------------------------------------------- */
typedef struct { char *nome; Valor *v; int nivel; } Nome;
static Nome nomes[4096]; static int nnomes, nivel;

static void declarar(const char *nome, Valor *v) {
    if (nnomes >= 4096) morrer("nomes demais");
    nomes[nnomes].nome = xstrndup(nome, strlen(nome)); nomes[nnomes].v = v; nomes[nnomes].nivel = nivel; nnomes++;
}
static Valor *achar(const char *nome, int linha) {
    for (int i = nnomes - 1; i >= 0; i--) if (!strcmp(nomes[i].nome, nome)) return nomes[i].v;
    morrer("linha %d: nome desconhecido '%s'", linha, nome);
    return NULL;
}
static void abrir_escopo(void) { nivel++; }
static void fechar_escopo(void) { while (nnomes > 0 && nomes[nnomes - 1].nivel == nivel) nnomes--; nivel--; }

/* -----------------------------------------------------------------------------
 * 5. REGRAS GERADAS
 * ----------------------------------------------------------------------------- */
enum { R_TEXTO, R_INICIO, R_INTEIRA, R_SUFIXOS, R_GERUNDIO };
static const char *NOME_TIPO[] = {"R_TEXTO", "R_INICIO", "R_INTEIRA", "R_SUFIXOS", "R_GERUNDIO"};
#define MAX_REGRAS 60000
typedef struct { int tipo, acento, linha; unsigned char *a, *n; size_t la, ln; char *fa, *fn; } Regra;
static Regra regras[MAX_REGRAS]; static int nregras, por_tipo[5], vazias, cortadas;

/* Item da tabela na ordem de saída: regra (>= 0) ou comentário do motor (-1 - índice) */
static int *ordem; static int nordem, capordem;
static void por_na_ordem(int x) {
    if (nordem == capordem) { capordem = capordem ? capordem * 2 : 8192; ordem = xrealloc(ordem, (size_t)capordem * sizeof(int)); }
    ordem[nordem++] = x;
}
/* comentários do motor que vêm antes da linha 'linha' entram antes da regra */
static void soltar_comentarios(int linha) {
    while (com_saiu < ncom && com[com_saiu].linha < linha) { por_na_ordem(-1 - com_saiu); com_saiu++; }
}

static char *gerar_grafia(const unsigned char *s, size_t n) {
    char *o = xmalloc(n * 4 + 3); size_t k = 0;
    o[k++] = '"';
    for (size_t i = 0; i < n; i++) {
        unsigned char c = s[i];
        if (c == '"' || c == '\\') { o[k++] = '\\'; o[k++] = (char)c; }
        else if (c == '?' && i + 1 < n && s[i + 1] == '?') { o[k++] = '\\'; o[k++] = '?'; }
        else if (c < 0x20 || c == 0x7f) { k += (size_t)sprintf(o + k, "\\%03o", c); }
        else o[k++] = (char)c;
    }
    o[k++] = '"'; o[k] = 0;
    return o;
}

static const unsigned char *bytes_de(const Valor *v, size_t *n, int linha) {
    if (v->tipo != V_STR && v->tipo != V_BUF) morrer("linha %d: argumento de regra nao e texto", linha);
    *n = v->ns;
    return v->s;
}

static void emitir_regra(int tipo, const Valor *va, const Valor *vn, int linha_chamada) {
    size_t la, ln;
    const unsigned char *a = bytes_de(va, &la, linha_chamada), *n = bytes_de(vn, &ln, linha_chamada);
    int linha = (va->tipo == V_STR && va->linha) ? va->linha : linha_chamada;
    /* o motor ve so ate o primeiro byte zero */
    size_t za = strlen((const char *)a), zn = strlen((const char *)n);
    int corta = za != la || zn != ln;
    la = za; ln = zn;
    soltar_comentarios(linha);
    if (la == 0) { vazias++; fprintf(stderr, "aviso: linha %d: regra com 'antigo' vazio (o motor ignora; fora da tabela)\n", linha); return; }
    if (nregras >= MAX_REGRAS) morrer("regras demais (aumente MAX_REGRAS)");
    if (la >= 65535 || ln >= 65535) morrer("linha %d: regra com texto grande demais para a tabela", linha);
    Regra *r = &regras[nregras];
    r->tipo = tipo; r->linha = linha;
    r->a = (unsigned char *)xstrndup((const char *)a, la); r->la = la;
    r->n = (unsigned char *)xstrndup((const char *)n, ln); r->ln = ln;
    r->fa = (!corta && va->tipo == V_STR && va->fonte) ? va->fonte : gerar_grafia(a, la);
    r->fn = (!corta && vn->tipo == V_STR && vn->fonte) ? vn->fonte : gerar_grafia(n, ln);
    r->acento = 0;
    if (tipo == R_INICIO) {   /* mesma conta de substituir_inicio_palavra() no motor */
        int x = 0, y = 0;
        for (size_t k = 0; k < la; k++) if (a[k] >= 0x80) x++;
        for (size_t k = 0; k < ln; k++) if (n[k] >= 0x80) y++;
        r->acento = y > x;
        if (strchr((const char *)r->a, 'h') != NULL && strchr((const char *)r->n, 'h') == NULL) r->acento = 0;
        if (la > 0 && r->a[la - 1] < 0x80 && !isalpha(r->a[la - 1])) r->acento = 0;
    }
    por_na_ordem(nregras);
    nregras++; por_tipo[tipo]++;
}

static void emitir_op(int tipo, int linha) {
    soltar_comentarios(linha);
    if (nregras >= MAX_REGRAS) morrer("regras demais");
    Regra *r = &regras[nregras];
    memset(r, 0, sizeof(*r));
    r->tipo = tipo; r->linha = linha; r->fa = "\"\""; r->fn = "\"\"";
    r->a = (unsigned char *)""; r->n = (unsigned char *)"";
    por_na_ordem(nregras);
    nregras++; por_tipo[tipo]++;
}

/* -----------------------------------------------------------------------------
 * 6. INTERPRETADOR
 *    'exec' = 0 só passa pelos tokens (ramo de if não tomado, fim de laço).
 * ----------------------------------------------------------------------------- */
static int pos;
static int eh(const char *s) { return !strcmp(tk[pos].txt, s) && tk[pos].tipo != T_STR; }
static void esperar(const char *s) {
    if (!eh(s)) morrer("linha %d: esperava '%s', veio '%s'", tk[pos].linha, s, tk[pos].txt);
    pos++;
}
static char *pegar_id(void) {
    if (tk[pos].tipo != T_ID) morrer("linha %d: esperava um nome, veio '%s'", tk[pos].linha, tk[pos].txt);
    return tk[pos++].txt;
}

static int tipo_troca(const char *fn) {
    if (!strcmp(fn, "substituir_texto")) return R_TEXTO;
    if (!strcmp(fn, "substituir_inicio_palavra")) return R_INICIO;
    if (!strcmp(fn, "substituir_palavra_inteira")) return R_INTEIRA;
    return -1;
}

static Valor *expr(int exec);

/* um ou mais literais seguidos ("a" "b") */
static Valor *literal(void) {
    unsigned char buf[8192], tmp[8192]; size_t n = 0;
    char fonte[16384] = ""; int linha = tk[pos].linha;
    while (tk[pos].tipo == T_STR) {
        size_t k = decodificar(tk[pos].txt, tmp, sizeof(tmp));
        if (n + k + 1 > sizeof(buf)) morrer("linha %d: literal grande demais", linha);
        memcpy(buf + n, tmp, k); n += k;
        if (strlen(fonte) + strlen(tk[pos].txt) + 2 > sizeof(fonte)) morrer("literal grande demais");
        if (fonte[0]) strcat(fonte, " ");
        strcat(fonte, tk[pos].txt);
        pos++;
    }
    Valor *v = v_novo(V_STR);
    v->s = xmalloc(n + 1); memcpy(v->s, buf, n); v->s[n] = 0; v->ns = n;
    v->fonte = xstrndup(fonte, strlen(fonte)); v->linha = linha;
    return v;
}

static Valor *primario(int exec) {
    int linha = tk[pos].linha;
    if (tk[pos].tipo == T_STR) return literal();
    if (tk[pos].tipo == T_NUM) {
        char *fimp; long n = strtol(tk[pos].txt, &fimp, 0);
        if (*fimp && strspn(fimp, "uUlL") != strlen(fimp)) morrer("linha %d: numero estranho '%s'", linha, tk[pos].txt);
        pos++; return exec ? v_int(n) : &VAZIO_INT;
    }
    if (eh("sizeof")) {
        pos++; esperar("(");
        Valor *v = expr(exec);
        esperar(")");
        return exec ? v_int(tam_de(v)) : &VAZIO_INT;
    }
    if (eh("(")) { pos++; Valor *v = expr(exec); esperar(")"); return v; }
    if (tk[pos].tipo == T_ID) {
        char *nome = pegar_id();
        return exec ? achar(nome, linha) : &VAZIO_INT;
    }
    morrer("linha %d: expressao desconhecida '%s'", linha, tk[pos].txt);
    return NULL;
}

static Valor *posfixo(int exec) {
    Valor *v = primario(exec);
    for (;;) {
        int linha = tk[pos].linha;
        if (eh("[")) {
            pos++; Valor *i = expr(exec); esperar("]");
            if (!exec) continue;
            if (v->tipo != V_LISTA || i->tipo != V_INT) morrer("linha %d: indice em algo que nao e tabela", linha);
            if (i->n < 0 || i->n >= v->nitens) morrer("linha %d: indice %ld fora da tabela (%d itens)", linha, i->n, v->nitens);
            v = v->itens[i->n];
        } else if (eh(".")) {
            pos++; char *campo = pegar_id();
            if (!exec) continue;
            if (v->tipo != V_STRUCT) morrer("linha %d: '.%s' em algo que nao e struct", linha, campo);
            int k = 0; while (k < v->nitens && strcmp(v->campos[k], campo)) k++;
            if (k == v->nitens) morrer("linha %d: campo '%s' nao existe", linha, campo);
            v = v->itens[k];
        } else return v;
    }
}

static Valor *unario(int exec) {
    int linha = tk[pos].linha;
    if (eh("(") && tk[pos + 1].tipo == T_ID && (!strcmp(tk[pos + 1].txt, "int") || !strcmp(tk[pos + 1].txt, "size_t") ||
        !strcmp(tk[pos + 1].txt, "long") || !strcmp(tk[pos + 1].txt, "unsigned")) && !strcmp(tk[pos + 2].txt, ")")) {
        pos += 3; Valor *v = unario(exec);           /* conversão (int): o valor já é inteiro */
        if (exec && v->tipo != V_INT) morrer("linha %d: conversao de algo que nao e numero", linha);
        return v;
    }
    if (eh("!")) { pos++; Valor *v = unario(exec); if (!exec) return v; if (v->tipo != V_INT) morrer("linha %d: '!' em texto", linha); return v_int(!v->n); }
    if (eh("-")) { pos++; Valor *v = unario(exec); if (!exec) return v; if (v->tipo != V_INT) morrer("linha %d: '-' em texto", linha); return v_int(-v->n); }
    return posfixo(exec);
}

static long como_int(Valor *v, int linha) { if (v->tipo != V_INT) morrer("linha %d: esperava numero", linha); return v->n; }

static Valor *mult(int exec) {
    Valor *a = unario(exec);
    while (eh("*") || eh("/") || eh("%")) {
        int linha = tk[pos].linha; char op = tk[pos].txt[0]; pos++;
        Valor *b = unario(exec);
        if (!exec) continue;
        long x = como_int(a, linha), y = como_int(b, linha);
        if ((op == '/' || op == '%') && y == 0) morrer("linha %d: divisao por zero", linha);
        a = v_int(op == '*' ? x * y : op == '/' ? x / y : x % y);
    }
    return a;
}
static Valor *soma(int exec) {
    Valor *a = mult(exec);
    while (eh("+") || eh("-")) {
        int linha = tk[pos].linha; char op = tk[pos].txt[0]; pos++;
        Valor *b = mult(exec);
        if (!exec) continue;
        a = v_int(op == '+' ? como_int(a, linha) + como_int(b, linha) : como_int(a, linha) - como_int(b, linha));
    }
    return a;
}
static Valor *relacao(int exec) {
    Valor *a = soma(exec);
    if (eh("<") || eh("<=") || eh(">") || eh(">=") || eh("==") || eh("!=")) {
        int linha = tk[pos].linha; char op[3]; snprintf(op, sizeof(op), "%s", tk[pos].txt); pos++;
        Valor *b = soma(exec);
        if (!exec) return a;
        long x = como_int(a, linha), y = como_int(b, linha); int r;
        if (!strcmp(op, "<")) r = x < y; else if (!strcmp(op, "<=")) r = x <= y;
        else if (!strcmp(op, ">")) r = x > y; else if (!strcmp(op, ">=")) r = x >= y;
        else if (!strcmp(op, "==")) r = x == y; else r = x != y;
        return v_int(r);
    }
    return a;
}
static Valor *expr(int exec) { return relacao(exec); }

/* inicializador { ... } de tabela: lista de listas, textos ou números */
static Valor *inicializador(void) {
    if (!eh("{")) return expr(1);
    int linha = tk[pos].linha; pos++;
    Valor *l = v_novo(V_LISTA); int cap = 0; l->linha = linha;
    while (!eh("}")) {
        if (tk[pos].tipo == T_FIM) morrer("linha %d: tabela sem fim", linha);
        Valor *it = inicializador();
        if (l->nitens == cap) { cap = cap ? cap * 2 : 64; l->itens = xrealloc(l->itens, (size_t)cap * sizeof(Valor *)); }
        l->itens[l->nitens++] = it;
        if (eh(",")) pos++; else if (!eh("}")) morrer("linha %d: esperava ',' ou '}' na tabela, veio '%s'", tk[pos].linha, tk[pos].txt);
    }
    pos++;
    return l;
}

/* static const char *X[] = {...};  static const char *X[][2] = {...};
   static const struct { const char *a; ...; int b; } X[] = {...}; */
static void declaracao_tabela(int exec) {
    int linha = tk[pos].linha;
    while (eh("static") || eh("const")) pos++;
    char *campos[32]; int ncampos = 0, eh_struct = 0;
    if (eh("struct")) {
        pos++; eh_struct = 1;
        if (tk[pos].tipo == T_ID) pos++;      /* struct com nome: o nome não importa */
        esperar("{");
        while (!eh("}")) {
            /* um campo: tipo ... nome ; */
            char *ultimo = NULL;
            while (!eh(";")) {
                if (tk[pos].tipo == T_FIM) morrer("linha %d: struct sem fim", linha);
                if (tk[pos].tipo == T_ID) ultimo = tk[pos].txt;
                else if (!eh("*")) morrer("linha %d: campo de struct estranho '%s'", tk[pos].linha, tk[pos].txt);
                pos++;
            }
            pos++;
            if (!ultimo || ncampos >= 32) morrer("linha %d: campo de struct estranho", linha);
            campos[ncampos++] = ultimo;
        }
        pos++;
    } else {
        if (!(eh("char") || eh("int"))) morrer("linha %d: tabela de tipo desconhecido '%s'", linha, tk[pos].txt);
        pos++;
        while (eh("*") || eh("const")) pos++;
    }
    char *nome = pegar_id();
    long dims[4]; int ndims = 0;
    while (eh("[")) {
        pos++;
        if (ndims >= 4) morrer("linha %d: dimensoes demais", linha);
        if (eh("]")) dims[ndims++] = -1; else { Valor *d = expr(1); dims[ndims++] = como_int(d, linha); }
        esperar("]");
    }
    esperar("=");
    Valor *v = inicializador();
    esperar(";");
    if (v->tipo != V_LISTA) morrer("linha %d: tabela '%s' sem { }", linha, nome);
    /* confere as dimensões fixas e monta as structs */
    for (int i = 0; i < v->nitens; i++) {
        Valor *it = v->itens[i];
        if (eh_struct) {
            if (it->tipo != V_LISTA || it->nitens != ncampos) morrer("linha %d: item %d de '%s' com campos diferentes", it->linha ? it->linha : linha, i, nome);
            it->tipo = V_STRUCT; it->campos = xmalloc(sizeof(char *) * (size_t)ncampos);
            for (int k = 0; k < ncampos; k++) it->campos[k] = campos[k];
        } else if (ndims >= 2) {
            if (it->tipo != V_LISTA || (dims[1] > 0 && it->nitens != dims[1])) morrer("linha %d: item %d de '%s' nao tem %ld colunas", linha, i, nome, dims[1]);
        }
    }
    if (ndims >= 1 && dims[0] > 0 && v->nitens != dims[0]) morrer("linha %d: '%s' tem %d itens, esperado %ld", linha, nome, v->nitens, dims[0]);
    if (exec) declarar(nome, v);
}

/* snprintf(buf, sizeof(buf), "fmt", args...) só com %s e %% */
static void fazer_snprintf(int exec) {
    int linha = tk[pos].linha; pos++;
    esperar("(");
    char *nbuf = pegar_id();
    esperar(",");
    Valor *tam = expr(exec);
    esperar(",");
    Valor *fmt = expr(exec);
    Valor *args[16]; int nargs = 0;
    while (eh(",")) { pos++; if (nargs >= 16) morrer("linha %d: argumentos demais", linha); args[nargs++] = expr(exec); }
    esperar(")"); esperar(";");
    if (!exec) return;
    Valor *b = achar(nbuf, linha);
    if (b->tipo != V_BUF) morrer("linha %d: snprintf em '%s', que nao e char[]", linha, nbuf);
    long n = como_int(tam, linha);
    if (n > b->cap) morrer("linha %d: snprintf com tamanho %ld maior que %s[%ld]", linha, n, nbuf, b->cap);
    if (fmt->tipo != V_STR) morrer("linha %d: formato do snprintf nao e literal", linha);
    unsigned char out[8192]; size_t k = 0; int a = 0;
    for (size_t i = 0; i < fmt->ns; i++) {
        if (fmt->s[i] != '%') { if (k < sizeof(out) - 1) out[k++] = fmt->s[i]; continue; }
        i++;
        if (i < fmt->ns && fmt->s[i] == '%') { out[k++] = '%'; continue; }
        if (i >= fmt->ns || fmt->s[i] != 's') morrer("linha %d: snprintf so com %%s (o gerador nao conhece este formato)", linha);
        if (a >= nargs) morrer("linha %d: snprintf com argumentos de menos", linha);
        size_t na; const unsigned char *s = bytes_de(args[a++], &na, linha);
        na = strlen((const char *)s);
        for (size_t j = 0; j < na && k < sizeof(out) - 1; j++) out[k++] = s[j];
    }
    if (a != nargs) morrer("linha %d: snprintf com argumentos demais", linha);
    if (n <= 0) morrer("linha %d: snprintf com tamanho %ld", linha, n);
    if ((long)k >= n) {   /* o snprintf de verdade corta; a tabela corta igual e avisa */
        cortadas++;
        fprintf(stderr, "aviso: linha %d: snprintf cortou o texto em %ld bytes (igual ao motor)\n", linha, n - 1);
        k = (size_t)(n - 1);
    }
    free(b->s);
    b->s = xmalloc(k + 1); memcpy(b->s, out, k); b->s[k] = 0; b->ns = k; b->linha = 0; b->fonte = NULL;
}

static void instrucao(int exec);

static void fazer_for(int exec) {
    int linha = tk[pos].linha; pos++;
    esperar("(");
    abrir_escopo();
    int tem_int = 0;
    if (eh("int")) { pos++; tem_int = 1; }
    char *var = pegar_id();
    esperar("=");
    Valor *ini = expr(exec);
    Valor *contador = NULL;
    if (exec) {
        if (tem_int) { contador = v_int(como_int(ini, linha)); declarar(var, contador); }
        else { contador = achar(var, linha); if (contador->tipo != V_INT) morrer("linha %d: contador nao e numero", linha); contador->n = como_int(ini, linha); }
    }
    esperar(";");
    int p_cond = pos;
    expr(0); esperar(";");
    int p_inc = pos;
    while (!eh(")")) { if (tk[pos].tipo == T_FIM) morrer("linha %d: for sem ')'", linha); pos++; }
    pos++;
    int p_corpo = pos;
    long voltas = 0;
    if (exec) {
        for (;;) {
            pos = p_cond;
            Valor *c = expr(1); esperar(";");
            if (!como_int(c, linha)) break;
            pos = p_corpo; instrucao(1);
            pos = p_inc;
            /* só i++ / ++i / i += N */
            if (tk[pos].tipo == T_ID && !strcmp(tk[pos].txt, var) && !strcmp(tk[pos + 1].txt, "++") && !strcmp(tk[pos + 2].txt, ")")) contador->n++;
            else if (!strcmp(tk[pos].txt, "++") && !strcmp(tk[pos + 1].txt, var) && !strcmp(tk[pos + 2].txt, ")")) contador->n++;
            else if (!strcmp(tk[pos].txt, var) && !strcmp(tk[pos + 1].txt, "+=") && tk[pos + 2].tipo == T_NUM && !strcmp(tk[pos + 3].txt, ")")) contador->n += strtol(tk[pos + 2].txt, NULL, 0);
            else morrer("linha %d: incremento de for desconhecido", linha);
            if (++voltas > 10000000) morrer("linha %d: laco for sem fim?", linha);
        }
    }
    pos = p_corpo; instrucao(0);   /* só para achar o fim do corpo */
    fechar_escopo();
}

static void instrucao(int exec) {
    int linha = tk[pos].linha;
    if (tk[pos].tipo == T_FIM) morrer("fim inesperado do arquivo");
    if (eh("{")) {
        pos++; abrir_escopo();
        while (!eh("}")) instrucao(exec);
        pos++; fechar_escopo();
        return;
    }
    if (eh(";")) { pos++; return; }
    if (eh("static") || eh("const")) { declaracao_tabela(exec); return; }
    if (eh("int")) {
        pos++; char *nome = pegar_id(); esperar("=");
        Valor *v = expr(exec); esperar(";");
        if (exec) declarar(nome, v_int(como_int(v, linha)));
        return;
    }
    if (eh("char")) {
        pos++;
        for (;;) {
            char *nome = pegar_id(); esperar("[");
            Valor *t = expr(exec); esperar("]");
            if (exec) {
                Valor *b = v_novo(V_BUF); b->cap = como_int(t, linha);
                if (b->cap <= 0) morrer("linha %d: char %s[%ld]", linha, nome, b->cap);
                b->s = xmalloc(1); b->s[0] = 0;
                declarar(nome, b);
            }
            if (eh(",")) { pos++; continue; }
            esperar(";"); break;
        }
        return;
    }
    if (eh("for")) { fazer_for(exec); return; }
    if (eh("if")) {
        pos++; esperar("(");
        Valor *c = expr(exec); esperar(")");
        int tomar = exec && como_int(c, linha);
        instrucao(tomar);
        if (eh("else")) { pos++; instrucao(exec && !tomar); }
        return;
    }
    if (eh("snprintf")) { fazer_snprintf(exec); return; }
    if (tk[pos].tipo == T_ID && tipo_troca(tk[pos].txt) >= 0) {
        int tipo = tipo_troca(tk[pos].txt); pos++;
        esperar("("); esperar("texto"); esperar(",");
        Valor *a = expr(exec); esperar(",");
        Valor *n = expr(exec); esperar(")"); esperar(";");
        if (exec) emitir_regra(tipo, a, n, linha);
        return;
    }
    if (eh("atualizar_sufixos_e_enclises") || eh("converter_infinitivo_lusitano_para_gerundio")) {
        int tipo = eh("atualizar_sufixos_e_enclises") ? R_SUFIXOS : R_GERUNDIO; pos++;
        esperar("("); esperar("texto"); esperar(")"); esperar(";");
        if (exec) emitir_op(tipo, linha);
        return;
    }
    morrer("linha %d: instrucao desconhecida em atualizar_ortografia: '%s %s %s'\n"
           "  O gerador so conhece as formas de regra descritas no topo de gerar_kernel.c.\n"
           "  Escreva a regra num desses formatos, ou ensine o gerador (e rode o teste).",
           linha, tk[pos].txt, tk[pos + 1].txt, tk[pos + 2].txt);
}

/* -----------------------------------------------------------------------------
 * 7. CÓPIA DAS PARTES 1 E 3 DO MOTOR (motor_secoes.inc)
 * ----------------------------------------------------------------------------- */

/* pula comentário, literal de texto ou de caractere a partir de s[i]; devolve o novo i */
static size_t pular_nao_codigo(const char *s, size_t i, size_t n) {
    if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') i++; return i; }
    if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') { i += 2; while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) i++; return i + 2; }
    if (s[i] == '"' || s[i] == '\'') { char q = s[i++]; while (i < n && s[i] != q) { if (s[i] == '\\') i++; i++; } return i + 1; }
    return i;
}

/* começo do cabeçalho "/" "* ---...\n- N. ..." da parte N do motor */
static size_t achar_parte(const char *s, size_t n, int parte) {
    char marca[16]; snprintf(marca, sizeof(marca), "\n- %d. ", parte);
    const char *p = strstr(s, marca);
    if (!p) morrer("nao achei o cabecalho da parte %d no motor", parte);
    const char *c = p;
    while (c > s && !(c[0] == '/' && c[1] == '*')) c--;
    if ((size_t)(p - c) > 200) morrer("cabecalho da parte %d estranho", parte);
    (void)n;
    return (size_t)(c - s);
}

/* acha "\nvoid NOME(" e devolve [ini, fim) da função inteira (com a linha em branco depois) */
static int achar_funcao(const char *s, size_t ini, size_t fim, const char *nome, size_t *f_ini, size_t *f_fim) {
    char marca[128]; snprintf(marca, sizeof(marca), "\nvoid %s(", nome);
    const char *p = strstr(s + ini, marca);
    if (!p || (size_t)(p - s) >= fim) return 0;
    size_t i = (size_t)(p - s) + 1;
    *f_ini = i;
    while (i < fim && s[i] != '{') i++;
    int prof = 0;
    while (i < fim) {
        size_t j = pular_nao_codigo(s, i, fim);
        if (j != i) { i = j; continue; }
        if (s[i] == '{') prof++;
        else if (s[i] == '}') { prof--; if (prof == 0) { i++; break; } }
        i++;
    }
    if (prof != 0) morrer("funcao %s sem fim", nome);
    if (i < fim && s[i] == '\n') i++;
    *f_fim = i;
    return 1;
}

static unsigned long long fnv64(const char *s, size_t n, unsigned long long h) {
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ull; }
    return h;
}

/* confere que o trecho copiado não tem E/S nem estado que muda */
static void conferir_trecho(const char *s, size_t n, const char *qual) {
    static const char *proibidos[] = {"printf", "fprintf", "puts", "putchar", "fputs", "fwrite", "system", "fopen",
        "fclose", "FILE", "getchar", "fgets", "fgetc", "stdin", "stdout", "stderr", "exit", "malloc", "calloc",
        "realloc", "free", "getenv", "setlocale", "time", "localtime", "rand", "strtok", NULL};
    int prof = 0, linha = 1;
    for (size_t i = 0; i < n;) {
        size_t j = pular_nao_codigo(s, i, n);
        if (j != i) { for (size_t k = i; k < j && k < n; k++) if (s[k] == '\n') linha++; i = j; continue; }
        if (s[i] == '\n') linha++;
        if (s[i] == '{') prof++;
        if (s[i] == '}') prof--;
        if (isalpha((unsigned char)s[i]) || s[i] == '_') {
            size_t k = i; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '_')) k++;
            for (int p = 0; proibidos[p]; p++)
                if (strlen(proibidos[p]) == k - i && !strncmp(s + i, proibidos[p], k - i))
                    morrer("%s: '%s' na linha %d do trecho copiado (o kernel nao faz E/S nem guarda estado)", qual, proibidos[p], linha);
            if (prof > 0 && k - i == 6 && !strncmp(s + i, "static", 6)) {
                size_t m = k; while (m < n && isspace((unsigned char)s[m])) m++;
                if (strncmp(s + m, "const", 5) != 0)
                    morrer("%s: variavel 'static' sem 'const' na linha %d do trecho copiado (o kernel tem de ser reentrante)", qual, linha);
            }
            i = k; continue;
        }
        i++;
    }
}

/* escreve o trecho pondo "static " nas definições do nível de fora (coluna 0, fora de comentário) */
static void escrever_com_static(FILE *o, const char *s, size_t n) {
    static const char *tipos[] = {"const ", "void ", "int ", "char ", "unsigned ", "long ", "size_t ", "double ", "float ", "struct ", NULL};
    int prof = 0, em_com = 0;
    size_t i = 0;
    while (i < n) {
        /* início de linha */
        if (prof == 0 && !em_com) {
            for (int t = 0; tipos[t]; t++)
                if (!strncmp(s + i, tipos[t], strlen(tipos[t]))) { fputs("static ", o); break; }
        }
        /* copia a linha, acompanhando chaves e comentários */
        while (i < n) {
            char c = s[i];
            if (em_com) {
                if (c == '*' && i + 1 < n && s[i + 1] == '/') { fputc('*', o); fputc('/', o); i += 2; em_com = 0; continue; }
                fputc(c, o); i++;
                if (c == '\n') break;
                continue;
            }
            if (c == '/' && i + 1 < n && s[i + 1] == '*') { em_com = 1; fputc('/', o); fputc('*', o); i += 2; continue; }
            if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') fputc(s[i++], o); continue; }
            if (c == '"' || c == '\'') { size_t j = pular_nao_codigo(s, i, n); fwrite(s + i, 1, j - i, o); i = j; continue; }
            if (c == '{') prof++;
            if (c == '}') prof--;
            fputc(c, o); i++;
            if (c == '\n') break;
        }
    }
}

/* -----------------------------------------------------------------------------
 * 8. PRINCIPAL
 * ----------------------------------------------------------------------------- */
#define BG(c0, c1) ((((unsigned)(c0) * 131u) + (unsigned)(c1)) & 4095u)

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "uso: gerar_kernel <motor.biblia.c> <pasta de saida (gerado)>\n");
        return 1;
    }
    size_t n; char *s = ler_tudo(argv[1], &n);
    if (memchr(s, '\r', n)) morrer("o motor tem CR (\\r): converta para LF antes de gerar");
    const char *pasta = argv[2];
    /* só o nome do arquivo no cabeçalho: o mesmo motor gera o mesmo .inc no Windows e no Linux */
    const char *nome_motor = argv[1];
    for (const char *q = argv[1]; *q; q++) if (*q == '/' || *q == '\\') nome_motor = q + 1;

    char sha[65]; { Sha256 h; sha256_ini(&h); sha256_add(&h, s, n); sha256_fim(&h, sha); }

    /* --- MAX_LINHA --- */
    const char *ml = strstr(s, "\n#define MAX_LINHA ");
    if (!ml) morrer("nao achei #define MAX_LINHA");
    long max_linha = strtol(ml + 19, NULL, 10);
    if (max_linha < 256) morrer("MAX_LINHA estranho: %ld", max_linha);

    /* --- partes 1 e 3 --- */
    size_t p1 = achar_parte(s, n, 1), p2 = achar_parte(s, n, 2), p3 = achar_parte(s, n, 3), p4 = achar_parte(s, n, 4);
    if (!(p1 < p2 && p2 < p3 && p3 < p4)) morrer("as partes 1..4 do motor nao estao em ordem");

    static const char *tiradas[] = {"substituir_texto", "substituir_inicio_palavra", "substituir_palavra_inteira", "atualizar_ortografia"};
    size_t t_ini[4], t_fim[4];
    unsigned long long assinatura = 14695981039346656037ull;
    for (int k = 0; k < 4; k++) {
        if (!achar_funcao(s, p3, p4, tiradas[k], &t_ini[k], &t_fim[k])) morrer("nao achei a funcao %s na parte 3", tiradas[k]);
        if (k < 3) assinatura = fnv64(s + t_ini[k], t_fim[k] - t_ini[k], assinatura);
    }
    for (int a = 0; a < 4; a++) for (int b = a + 1; b < 4; b++)
        if (t_ini[b] < t_ini[a]) { size_t x = t_ini[a]; t_ini[a] = t_ini[b]; t_ini[b] = x; x = t_fim[a]; t_fim[a] = t_fim[b]; t_fim[b] = x; }

    conferir_trecho(s + p1, p2 - p1, "parte 1");
    {   /* parte 3 sem as 4 funções */
        size_t c = p3;
        for (int k = 0; k < 4; k++) { conferir_trecho(s + c, t_ini[k] - c, "parte 3"); c = t_fim[k]; }
        conferir_trecho(s + c, p4 - c, "parte 3");
    }

    /* --- corpo de atualizar_ortografia() --- */
    size_t ao_ini = 0, ao_fim = 0;
    achar_funcao(s, p3, p4, "atualizar_ortografia", &ao_ini, &ao_fim);
    const char *abre = strchr(s + ao_ini, '{');
    int linha0 = 1; for (const char *q = s; q < abre; q++) if (*q == '\n') linha0++;
    tokenizar(s, (size_t)(abre - s), ao_fim, linha0);

    pos = 0;
    instrucao(1);      /* o corpo inteiro é um bloco { ... } */
    if (tk[pos].tipo != T_FIM) morrer("linha %d: sobrou codigo depois de atualizar_ortografia", tk[pos].linha);
    soltar_comentarios(1 << 30);

    /* ===== motor_secoes.inc ===== */
    FILE *o = criar(pasta, "motor_secoes.inc");
    fprintf(o,
        "/* =============================================================================\n"
        " * motor_secoes.inc — GERADO por gerador/gerar_kernel.c. NÃO EDITE À MÃO.\n"
        " *\n"
        " * O que é: as partes 1 (tabelas de livros) e 3 (limpeza do Markdown, gerúndio,\n"
        " *          sufixos/ênclises) do motor.biblia.c, copiadas como estão, com \"static\"\n"
        " *          na frente de cada definição (assim não brigam com outra cópia do motor).\n"
        " *          Ficaram de fora substituir_texto, substituir_inicio_palavra,\n"
        " *          substituir_palavra_inteira e atualizar_ortografia: no kernel elas viram a\n"
        " *          tabela regras_tabela.inc e as trocas rápidas de biblia_kernel.c.\n"
        " * Por quê: o kernel usa exatamente o mesmo código do motor nessas partes; mudou o\n"
        " *          motor, rode o gerador de novo e esta cópia acompanha.\n"
        " * Formato criado em 27/11/2026. Fonte: %s\n"
        " *          (SHA-256 do motor: %s)\n"
        " * ============================================================================= */\n\n", nome_motor, sha);
    fprintf(o, "#define MAX_LINHA %ld\n\n", max_linha);
    escrever_com_static(o, s + p1, p2 - p1);
    {
        size_t c = p3;
        for (int k = 0; k < 4; k++) {
            escrever_com_static(o, s + c, t_ini[k] - c);
            fprintf(o, "/* [kernel] %s() do motor não é copiada aqui: %s */\n\n", tiradas[k],
                    k < 3 ? "a cópia rápida e fiel dela é bk_troca_texto()/bk_troca_palavra() em biblia_kernel.c"
                          : "as regras dela estão em regras_tabela.inc, na mesma ordem, e quem as aplica é bk_atualizar_no_lugar()");
            c = t_fim[k];
        }
        escrever_com_static(o, s + c, p4 - c);
    }
    fclose(o);

    /* ===== regras_tabela.inc ===== */
    o = criar(pasta, "regras_tabela.inc");
    fprintf(o,
        "/* =============================================================================\n"
        " * regras_tabela.inc — GERADO por gerador/gerar_kernel.c. NÃO EDITE À MÃO.\n"
        " *\n"
        " * O que é: todas as regras de atualizar_ortografia() do motor, NA MESMA ORDEM,\n"
        " *          uma por linha:  R(tipo, \"antigo\", \"novo\", acento), seguida da linha no motor\n"
        " *            R_TEXTO    = substituir_texto            R_SUFIXOS  = atualizar_sufixos_e_enclises\n"
        " *            R_INICIO   = substituir_inicio_palavra   R_GERUNDIO = converter_infinitivo_lusitano_para_gerundio\n"
        " *            R_INTEIRA  = substituir_palavra_inteira\n"
        " *          acento = a conta \"a regra acrescenta acento?\" de substituir_inicio_palavra,\n"
        " *          feita aqui uma vez (no motor ela é feita em cada chamada).\n"
        " *          Os laços do motor (mesóclise, -has, zona invisível, nomes próprios, revisão)\n"
        " *          já estão abertos: cada volta do laço é uma linha. Os comentários do motor\n"
        " *          estão no mesmo lugar, para quem lê achar cada parte (1 a 12).\n"
        " * Por quê: o kernel percorre esta tabela com um índice e pula as regras que não\n"
        " *          podem casar no versículo, em vez de chamar as %d regras uma a uma.\n"
        " * Para mudar uma regra: mude no motor.biblia.c e rode o gerador (veja LEIAME.md).\n"
        " * Formato criado em 27/11/2026. Fonte: %s\n"
        " *          (SHA-256 do motor: %s)\n"
        " * Regras: %d (texto %d, início %d, inteira %d, sufixos %d, gerúndio %d).\n"
        " * ============================================================================= */\n\n",
        nregras, nome_motor, sha, nregras, por_tipo[0], por_tipo[1], por_tipo[2], por_tipo[3], por_tipo[4]);
    fprintf(o, "/* Assinatura (FNV-1a 64) do texto de substituir_texto, substituir_inicio_palavra e\n"
               "   substituir_palavra_inteira no motor. biblia_kernel.c confere este valor. */\n");
    fprintf(o, "#define BK_GERADO_ASSINATURA_TROCAS 0x%016llxull\n", assinatura);
    fprintf(o, "#define BK_GERADO_MAX_LINHA %ld\n", max_linha);
    fprintf(o, "#define BK_GERADO_TOTAL_REGRAS %d\n", nregras);
    fprintf(o, "#define BK_GERADO_SHA_MOTOR \"%s\"\n\n", sha);
    fprintf(o, "#ifdef R\n");
    for (int i = 0; i < nordem; i++) {
        if (ordem[i] < 0) { fprintf(o, "%s\n", com[-1 - ordem[i]].txt); continue; }
        Regra *r = &regras[ordem[i]];
        fprintf(o, "R(%s, %s, %s, %d) /* linha %d */\n", NOME_TIPO[r->tipo], r->fa, r->fn, r->acento, r->linha);
    }
    fprintf(o, "#endif\n");
    fclose(o);

    /* ===== regras_indice.inc ===== */
    if (nregras > 65535) morrer("regras demais para indice de 16 bits");
    static unsigned cont[4096], ini[4097], cur[4096];
    static unsigned short lista[MAX_REGRAS];
    int palavras = (nregras + 63) / 64;
    unsigned long long *sempre = xmalloc(sizeof(unsigned long long) * (size_t)palavras);
    memset(sempre, 0, sizeof(unsigned long long) * (size_t)palavras);
    for (int i = 0; i < nregras; i++) {
        if (regras[i].tipo >= R_SUFIXOS || regras[i].la < 2) sempre[i >> 6] |= 1ull << (i & 63);
        else cont[BG(regras[i].a[0], regras[i].a[1])]++;
    }
    for (int h = 0; h < 4096; h++) ini[h + 1] = ini[h] + cont[h];
    memcpy(cur, ini, sizeof(cur));
    for (int i = 0; i < nregras; i++)
        if (!(regras[i].tipo >= R_SUFIXOS || regras[i].la < 2)) lista[cur[BG(regras[i].a[0], regras[i].a[1])]++] = (unsigned short)i;
    o = criar(pasta, "regras_indice.inc");
    fprintf(o,
        "/* =============================================================================\n"
        " * regras_indice.inc — GERADO por gerador/gerar_kernel.c. NÃO EDITE À MÃO.\n"
        " *\n"
        " * O que é: o índice das regras de regras_tabela.inc pelo 1º par de bytes do \"antigo\".\n"
        " *   BK_BG(c0, c1)     = número do par (0..4095), o mesmo usado no kernel;\n"
        " *   BK_IDX_INI[h]     = onde começam, em BK_IDX_REGRA, as regras do par h;\n"
        " *   BK_IDX_REGRA[]    = números das regras, em ordem crescente dentro de cada par;\n"
        " *   BK_IDX_SEMPRE[]   = regras que sempre entram na fila (sufixos, gerúndio e\n"
        " *                       regras de 1 byte), um bit por regra.\n"
        " * Por quê: o kernel só visita as regras cujo 1º par já apareceu no versículo.\n"
        " *          É tabela const, pronta na compilação: nada é montado ao rodar.\n"
        " * Formato criado em 27/11/2026. Fonte: o mesmo motor de regras_tabela.inc\n"
        " *          (SHA-256 do motor: %s)\n"
        " * ============================================================================= */\n\n", sha);
    fprintf(o, "#define BK_BG(c0, c1) ((((unsigned)(c0) * 131u) + (unsigned)(c1)) & 4095u)\n");
    fprintf(o, "#define BK_IDX_TOTAL_REGRAS %d\n", nregras);
    fprintf(o, "static const unsigned short BK_IDX_INI[4097] = {");
    for (int h = 0; h <= 4096; h++) fprintf(o, "%s%u,", h % 16 ? "" : "\n", ini[h]);
    fprintf(o, "\n};\nstatic const unsigned short BK_IDX_REGRA[%u] = {", ini[4096] ? ini[4096] : 1);
    for (unsigned k = 0; k < ini[4096]; k++) fprintf(o, "%s%u,", k % 16 ? "" : "\n", lista[k]);
    if (!ini[4096]) fprintf(o, "0");
    fprintf(o, "\n};\nstatic const unsigned long long BK_IDX_SEMPRE[%d] = {", palavras);
    for (int w = 0; w < palavras; w++) fprintf(o, "%s0x%llxull,", w % 4 ? "" : "\n", sempre[w]);
    fprintf(o, "\n};\n");
    fclose(o);

    printf("motor: %s\nSHA-256: %s\nMAX_LINHA=%ld\n", argv[1], sha, max_linha);
    printf("regras=%d  texto=%d inicio=%d inteira=%d sufixos=%d gerundio=%d  (vazias ignoradas=%d, snprintf cortados=%d)\n",
           nregras, por_tipo[0], por_tipo[1], por_tipo[2], por_tipo[3], por_tipo[4], vazias, cortadas);
    printf("comentarios do motor levados para a tabela: %d\n", ncom);
    printf("assinatura das trocas: 0x%016llx\n", assinatura);
    return 0;
}
