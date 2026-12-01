# =============================================================================
# conferir_tabela.ps1 — confere gerado/regras_tabela.inc contra as chamadas reais
#                       de atualizar_ortografia() no motor (veja conferir_tabela.c).
#
# O que faz: copia o motor para trabalho/motor_traco.c, troca SÓ dentro de
#            atualizar_ortografia() cada chamada de regra por um registro TR_*,
#            compila com teste/conferir_tabela.c e roda. O motor original não muda.
# Por quê:   prova que a tabela tem todas as regras do motor, na mesma ordem.
# Uso:       powershell -File teste\conferir_tabela.ps1 [-Motor <motor.biblia.c>]
# Data:      27/11/2026. Fonte: motor.biblia.c do app Windows.
# =============================================================================
param(
    [string]$Motor = "C:\Users\Shalom\Documents\biblia-almeida-1911-windows-app\motor\motor.biblia.c"
)
$ErrorActionPreference = "Stop"
$raiz = Split-Path -Parent $PSScriptRoot
New-Item -ItemType Directory -Force "$raiz\trabalho" | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding($false)
$s = [IO.File]::ReadAllText($Motor, $utf8)
$ini = $s.IndexOf("void atualizar_ortografia(char *texto) {")
if ($ini -lt 0) { throw "nao achei atualizar_ortografia no motor" }
$fim = $s.IndexOf("`n}`n", $ini)
$corpo = $s.Substring($ini, $fim - $ini)
$corpo = $corpo.Replace("substituir_texto(texto,", "TR_T(texto,")
$corpo = $corpo.Replace("substituir_inicio_palavra(texto,", "TR_I(texto,")
$corpo = $corpo.Replace("substituir_palavra_inteira(texto,", "TR_W(texto,")
$corpo = $corpo.Replace("atualizar_sufixos_e_enclises(texto)", "TR_S(texto)")
$corpo = $corpo.Replace("converter_infinitivo_lusitano_para_gerundio(texto)", "TR_G(texto)")
$prot = "void TR_T(char*,const char*,const char*); void TR_I(char*,const char*,const char*);`n" +
        "void TR_W(char*,const char*,const char*); void TR_S(char*); void TR_G(char*);`n"
$copia = $s.Substring(0, $ini) + $prot + $corpo + $s.Substring($fim)
[IO.File]::WriteAllText("$raiz\trabalho\motor_traco.c", $copia, $utf8)
gcc -O1 -w "-Dmain=motor_main_nao_usado" -c "$raiz\trabalho\motor_traco.c" -o "$raiz\trabalho\motor_traco.o"
if ($LASTEXITCODE -ne 0) { throw "falhou ao compilar a copia do motor" }
gcc -O1 -w "$raiz\teste\conferir_tabela.c" "$raiz\trabalho\motor_traco.o" -o "$raiz\trabalho\conferir_tabela.exe"
if ($LASTEXITCODE -ne 0) { throw "falhou ao compilar conferir_tabela" }
& "$raiz\trabalho\conferir_tabela.exe"
exit $LASTEXITCODE
