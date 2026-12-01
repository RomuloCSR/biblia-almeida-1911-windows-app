# =============================================================================
# rodar_testes.ps1 — gera as tabelas, compila e roda todos os testes do kernel (Windows).
#
# O que faz (o mesmo de rodar_testes.sh):
#   1. compila o gerador e gera as tabelas numa pasta temporária; se forem diferentes
#      de gerado\, avisa que gerado\ está velho (rode com -Gerar para regravar);
#   2. compila o kernel com -Wall -Wextra;
#   3. teste_regressao com o kernel (8 threads) e com o motor original;
#   4. comparar (motor × kernel em 7 conjuntos, com tempo);
#   5. varredura_kernel e, se -Ref for dada, compara os 4 arquivos com os da referência;
#   6. conferir_tabela (tabela gerada × chamadas reais do motor).
# Por quê: um comando só prova que o kernel continua igual ao motor.
# Uso:  powershell -File rodar_testes.ps1 [-Motor <pasta do motor>] [-Textos <pasta textos>]
#                                         [-Ref <pasta com todos_versos.tsv...>] [-Gerar]
# Data: 27/11/2026. Fonte: rodar_teste.ps1 do protótipo (biblia-build/kernel_rev).
# =============================================================================
param(
    [string]$Motor  = "C:\Users\Shalom\Documents\biblia-almeida-1911-windows-app\motor",
    [string]$Textos = "C:\Users\Shalom\Documents\biblia-almeida-1911-windows-app\textos",
    [string]$Ref    = "",
    [switch]$Gerar
)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$B = "trabalho\windows"
New-Item -ItemType Directory -Force "$B\gerado", "$B\varredura" | Out-Null
function Rodar([string]$o) { if ($LASTEXITCODE -ne 0) { Write-Host "FALHOU: $o"; exit 1 } }

Write-Host "== 1. gerador"
gcc -O2 -Wall -Wextra gerador/gerar_kernel.c -o "$B\gerar_kernel.exe"; Rodar "compilar gerador"
& "$B\gerar_kernel.exe" "$Motor\motor.biblia.c" "$B\gerado"; Rodar "gerar"
if ($Gerar) {
    Copy-Item "$B\gerado\*.inc" gerado\ -Force
    Write-Host "gerado\ regravado"
} else {
    foreach ($f in "regras_tabela.inc", "regras_indice.inc", "motor_secoes.inc") {
        if ((Get-FileHash "$B\gerado\$f").Hash -ne (Get-FileHash "gerado\$f").Hash) {
            Write-Host "FALHOU: gerado\$f esta velho em relacao ao motor. Rode com -Gerar e confira o diff."; exit 1
        }
    }
    Write-Host "gerado\ esta em dia com o motor (os 3 .inc sao iguais byte a byte)"
}

Write-Host "== 2. kernel (-Wall -Wextra)"
gcc -O2 -std=c99 -Wall -Wextra -pedantic -c biblia_kernel.c -o "$B\biblia_kernel.o"; Rodar "compilar kernel"

Write-Host "== 3. teste de regressao"
gcc -O2 -I. teste/teste_regressao.c biblia_kernel.c -o "$B\teste_regressao.exe"; Rodar "compilar teste"
gcc -O2 -w -I. "-I$Motor" -DBK_USAR_MOTOR_ORIGINAL teste/teste_regressao.c biblia_kernel.c -o "$B\teste_regressao_motor.exe"; Rodar "compilar teste (motor)"
& "$B\teste_regressao.exe" $Textos teste/golden/todos_versos.golden.tsv --threads 8; Rodar "teste_regressao (kernel)"
& "$B\teste_regressao_motor.exe" $Textos teste/golden/todos_versos.golden.tsv; Rodar "teste_regressao (motor)"

Write-Host "== 4. motor x kernel"
gcc -O2 -w -I. "-I$Motor" teste/comparar.c teste/motor_original_tu.c biblia_kernel.c -o "$B\comparar.exe"; Rodar "compilar comparar"
& "$B\comparar.exe" $Textos; Rodar "comparar"

Write-Host "== 5. varredura com o kernel"
gcc -O2 -Wall -Wextra teste/varredura_kernel.c -o "$B\varredura_kernel.exe"; Rodar "compilar varredura_kernel"
Push-Location "$B\varredura"; & "..\varredura_kernel.exe" $Textos; $rc = $LASTEXITCODE; Pop-Location
if ($rc -ne 0) { Write-Host "FALHOU: varredura_kernel"; exit 1 }
if ($Ref -ne "") {
    foreach ($f in "todos_versos.tsv", "versos.tsv", "palavras.tsv", "resumo.txt") {
        $r = (Get-FileHash "$Ref\$f").Hash; $k = (Get-FileHash "$B\varredura\$f").Hash
        if ($r -ne $k) { Write-Host "  ${f}: DIFERENTE da referencia"; exit 1 }
        Write-Host "  ${f}: IGUAL a referencia ($k)"
    }
}

Write-Host "== 6. tabela x chamadas reais do motor"
powershell -NoProfile -File teste\conferir_tabela.ps1 -Motor "$Motor\motor.biblia.c"; Rodar "conferir_tabela"
Write-Host "RESULTADO GERAL: PASSOU"
