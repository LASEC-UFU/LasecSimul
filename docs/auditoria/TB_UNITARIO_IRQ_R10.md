# IRQ100k atual e experimento de seleção antecipada de TB unitário

## Medição da composição atual

Após a [instalação local do runtime v7](RUNTIME_DESENVOLVIMENTO_F411_R10.md),
o benchmark de IRQ foi ligado novamente ao grafo verificado do Main
oficial. Compilou um cliente de benchmark e uma unidade privada de trace,
com um compilador; os objetos de produto foram reutilizados por hash.

Uma campanha de **56 janelas pareadas** comparou as DLLs v6 e v7, ambas
reconstruídas integralmente nas etapas anteriores. Alternou a ordem de
provedores/backends, com 100 ms virtuais de warmup e 100 ms medidos,
10.000 IRQs medidas a 100 kHz, fator Livre, relógio racional, owner no CPU 4,
perfilamento e captura de estado desligados durante throughput.

Não apareceu ganho de IRQ devido à captura numérica v7. A mediana pareada
v7/v6 ficou **0,9922** no exclusivo e **0,9901** no serviço. As medianas por
metade da campanha ficaram aproximadamente **0,279–0,283x** e
**0,288–0,290x**, respectivamente, para v7. Os ganhos de checkpoint
sintético anteriores não se converteram em maior vazão desta carga,
que continua com grants unitários e sem checkpoint por instrução.

Passaram quatro comparações completas de MMIO, quatro estados de RAM
warmup/final e quatro controles de firmware incorreto, além dos controles
do comparador. São 20.006 escritas Core por trace: sete de configuração
e 19.999 limpezas de TIM2_SR, em intervalos de 10.000 ns. Os registros
NVIC internos e os acessos RAM não fazem parte desse trace MMIO.

## Separação do custo do TCG

Duas DLLs diagnósticas privadas recompilaram duas unidades cada, mantendo
o grafo restante do Native v7. Todos os includes foram conferidos contra
os hashes do Native ou fontes diagnósticos próprios. A instrumentação
mantém chamadas/ordem de `cpu_exec_start`, `cpu_exec` e `cpu_exec_end`.
Não modifica o corpo de `cpu_exec` nem o tradutor.

Depois dos builds, passaram 12 execuções: três por backend e stride
67/61, cada uma com 10.000 IRQs medidas e encerramento limpo. Uma sonda
vazia na própria DLL fornece o piso de medição por processo.

| Fase | Exclusivo, ns | Serviço, ns |
|---|---:|---:|
| `cpu_exec_start` | 7,30 | 10,47 |
| `cpu_exec` | 579,47 | 594,63 |
| `cpu_exec_end` | 8,14 | 8,74 |

São medianas das médias amostradas com desconto do piso, incluindo warmup.
Não são fatores de throughput. A concentração no corpo de execução não
justifica retirar os protocolos de entrada/saída, cuja parcela é pequena.

## Candidato privado

A inspeção do caminho de icount identificou uma oportunidade: um TB maior
que o saldo disponível pode ser recusado, e o TCG volta à busca com uma
contagem exata. Para o caso conhecido de grant de **uma** instrução,
`probe_unit_tb_hint.py` produz uma variante de `arm_slice.c` que pede
diretamente o TB limitado a uma instrução.

A variante só instala a dica para `tcg_cpu_exec`, com orçamento nativo
positivo e sem `cflags_next_tb` pendente. Deriva os flags de `curr_cflags`,
preservando depuração e chaining; não ativa CF_NOIRQ. Retira a própria
dica se não consumida, conservando overrides diferentes produzidos pelo
nativo. O decrementer, preparação/fechamento de icount, trabalho pendente,
interrupções, exceções, invalidação, MMIO e contador permanecem ativos.
Grants, frequência e Scheduler não mudam.

Foi recompilada **uma unidade**, com **721 objetos** reutilizados por hash.
Mantiveram-se os 205 exports/ordinais, imports e recursos do provedor v7.
A DLL e o fonte gerado são privados; `engine/cpu/tcg/arm_slice.c` e o
runtime instalado continuam iguais aos anteriores.

Uma segunda campanha de **56 janelas pareadas** comparou esse candidato
com v7, no mesmo Core e protocolo. Passaram novamente MMIO/RAM e os quatro
controles de firmware incorreto.

| Backend | Mediana pareada candidato/v7 | Pares mais rápidos | v7, medianas das metades | Candidato, medianas das metades |
|---|---:|---:|---:|---:|
| Exclusivo | 1,0759 | 11/14 | 0,2820x / 0,2832x | 0,3047x / 0,3030x |
| Serviço | 1,0715 | 9/14 | 0,2883x / 0,2881x | 0,3092x / 0,3113x |

Há dispersão relevante: razões por par de 0,767 a 1,501 no exclusivo e
0,864 a 1,340 no serviço, numa máquina em uso. Ambas as metades mostram
medianas maiores para o candidato. O resultado indica ganho de cerca de
**7% nesta carga**, ainda aproximadamente 0,30x; não resolve a regressão,
não demonstra 1,00x e não certifica outras frequências/firmwares.

## Corpus e cliente público

Passaram **232 processos** comparados com o replay aceito do Native v7:
160 de checkpoint/prefixo, 66 de laço e seis de save/load. Conferem os
JSONs de estado, RAM completa antes/depois, 17 registradores e os cinco
campos de relógio quando presentes, além das recusas e encerramento RCU.

Outros **oito processos** executam o cliente público com GCC/MSVC, contra
v7 e candidato, no modo original e em uma variante limitada a uma
instrução por chamada. Exercitam MMIO, IRQ, breakpoints, watchpoints,
escrita/invalidação de código, WFI, pedido de saída, idle e reset. O helper
da variante acumula retornos intermediários BUDGET; a primeira adaptação
não os tratava em todos os casos e falhou também contra v7. O helper foi
corrigido e a campanha completa repetida em pasta nova. Isso não foi uma
falha exclusiva do candidato.

## Evidência e próximos gates

O [manifesto](execucao/r10-unit-tb-hint/manifesto.json) e seu
`evidencia-texto.zip` publicam **799 entradas textuais**, com os recibos,
logs, estados, referências, RAM completa em hex deduplicado e fontes
próprios selecionados. SHA-256 do ZIP:
`51a910ba489bdf3a092e737e1488e681c95939f1784ad60a92895f7057d80ca4`.
Não incluem binários, corpos do SDK/QEMU ou telemetria do PC.

O leitor revalida os 112 resultados de throughput, os pares MMIO/RAM e
os 232 estados funcionais como dados, sem carregar DLL ou executar código
do ZIP. Dois controles alteram um registrador e uma fase de clock,
atualizando os recibos e hashes correspondentes. Ambos são recusados por
divergirem da referência. Seu [recibo](execucao/r10-unit-tb-hint/verificacao-evidencia.json)
e o teste reproduzível acompanham o pacote.

```powershell
python -B engine/integration/qemu-static/publish_unit_tb_hint.py --verify docs/auditoria/execucao/r10-unit-tb-hint
```

O próximo gate é integrar a alteração à receita fechada, conferir
overrides/saídas não consumidas, reconstruir o Native sem reúso e repetir
os testes com esse artefato antes de promover o runtime. O contrato de
aceitação temporal para lotes reais permanece aberto. Também continuam
abertos sustentação de fatores/Livre, outras plataformas, hardware,
soak/RSS, CI e distribuição/licenças. A meta completa não está concluída.
