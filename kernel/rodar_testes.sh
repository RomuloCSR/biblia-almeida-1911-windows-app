#!/bin/sh
# =============================================================================
# rodar_testes.sh — gera as tabelas, compila e roda todos os testes do kernel
#                   (Linux, macOS, WSL).
#
# O que faz:
#   1. compila o gerador e gera as tabelas numa pasta temporária; se forem diferentes
#      de gerado/, avisa que gerado/ está velho (rode com --gerar para regravar);
#   2. compila o kernel com -Wall -Wextra (e com SAN, se definido);
#   3. teste_regressao com o kernel (8 threads) e com o motor original;
#   4. comparar (motor × kernel em 7 conjuntos, com tempo);
#   5. varredura_kernel e, se REF for dada, compara os 4 arquivos com os da referência.
# Por quê: um comando só prova que o kernel continua igual ao motor.
# Uso:
#   sh rodar_testes.sh <pasta do motor> <pasta textos> [pasta de referência] [--gerar]
#   SAN="-fsanitize=address,undefined" sh rodar_testes.sh ...   (AddressSanitizer + UBSan)
# Data: 27/11/2026. Fonte: rodar_teste.sh do protótipo (biblia-build/kernel_rev).
# =============================================================================
set -e
MOTOR="$1"; TEXTOS="$2"; REF="$3"; GERAR="$4"
[ "$REF" = "--gerar" ] && { GERAR="--gerar"; REF=""; }
if [ -z "$MOTOR" ] || [ -z "$TEXTOS" ]; then
  echo "uso: sh rodar_testes.sh <pasta do motor> <pasta textos> [pasta de referencia] [--gerar]"; exit 2
fi
cd "$(dirname "$0")"
CC="${CC:-gcc}"
OPT="${OPT:--O2}"
B="trabalho/linux"
mkdir -p "$B/gerado" "$B/varredura"
FLAGS="$OPT -g $SAN"
[ -n "$SAN" ] && export ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"

echo "== 1. gerador"
$CC -O2 -Wall -Wextra gerador/gerar_kernel.c -o "$B/gerar_kernel"
"$B/gerar_kernel" "$MOTOR/motor.biblia.c" "$B/gerado"
if [ "$GERAR" = "--gerar" ]; then
  cp "$B/gerado/"*.inc gerado/
  echo "gerado/ regravado"
elif cmp -s "$B/gerado/regras_tabela.inc" gerado/regras_tabela.inc && \
     cmp -s "$B/gerado/regras_indice.inc" gerado/regras_indice.inc && \
     cmp -s "$B/gerado/motor_secoes.inc" gerado/motor_secoes.inc; then
  echo "gerado/ esta em dia com o motor (os 3 .inc sao iguais byte a byte)"
else
  echo "FALHOU: gerado/ esta velho em relacao ao motor. Rode com --gerar e confira o diff."; exit 1
fi

echo "== 2. kernel (-Wall -Wextra $SAN)"
$CC $FLAGS -std=c99 -Wall -Wextra -pedantic -c biblia_kernel.c -o "$B/biblia_kernel.o"

echo "== 3. teste de regressao"
$CC $FLAGS -I. teste/teste_regressao.c biblia_kernel.c -o "$B/teste_regressao" -lpthread
$CC $FLAGS -w -I. -I"$MOTOR" -DBK_USAR_MOTOR_ORIGINAL teste/teste_regressao.c biblia_kernel.c -o "$B/teste_regressao_motor" -lpthread
"$B/teste_regressao" "$TEXTOS" teste/golden/todos_versos.golden.tsv --threads 8
"$B/teste_regressao_motor" "$TEXTOS" teste/golden/todos_versos.golden.tsv

echo "== 4. motor x kernel"
$CC $FLAGS -w -I. -I"$MOTOR" teste/comparar.c teste/motor_original_tu.c biblia_kernel.c -o "$B/comparar"
"$B/comparar" "$TEXTOS"

echo "== 5. varredura com o kernel"
$CC $FLAGS -Wall -Wextra teste/varredura_kernel.c -o "$B/varredura_kernel"
( cd "$B/varredura" && "../varredura_kernel" "$TEXTOS" )
if [ -n "$REF" ]; then
  for f in todos_versos.tsv versos.tsv palavras.tsv resumo.txt; do
    # a referencia foi gravada no Windows (CRLF); aqui o arquivo sai com LF
    tr -d '\r' < "$REF/$f" > "$B/ref_$f"
    if cmp -s "$B/ref_$f" "$B/varredura/$f"; then echo "  $f: IGUAL a referencia ($(sha256sum "$B/varredura/$f" | cut -c1-64))"
    else echo "  $f: DIFERENTE da referencia"; exit 1; fi
  done
fi
echo "RESULTADO GERAL: PASSOU"
