/* =============================================================================
 * motor_original_tu.c — o motor.biblia.c original numa unidade de compilação à parte.
 *
 * O que faz: inclui o motor como está (main renomeado) e expõe duas funções com nome
 *            próprio, para o comparar.c chamar o motor e o kernel no mesmo programa.
 * Por quê:   o kernel tem as mesmas funções como "static"; separados em dois .c, os
 *            nomes não brigam na ligação.
 * Compilar:  gcc -O2 -w -I<pasta do motor> -c teste/motor_original_tu.c
 * Data:      27/11/2026. Fonte: motor.biblia.c do app Windows (sem mudança).
 * ============================================================================= */
#define main motor_main_nao_usado
#include "motor.biblia.c"
#undef main

void motor_original_atualizar(char *texto) { atualizar_ortografia(texto); }
void motor_original_limpar(const char *origem, char *destino) { limpar_texto_verso(origem, destino); }
